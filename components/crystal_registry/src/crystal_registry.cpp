/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */

#include "crystal_registry.hpp"

#include <algorithm>
#include <stdio.h>
#include <string.h>
#include <vector>
#include <deque>

#include "crystal_app.hpp"
#include "crystal_hal.hpp"
#include "crystal_package.hpp"
#include "esp_brookesia.hpp"
#include "esp_log.h"

static const char *TAG = "crystal_registry";

namespace {
struct RegistryRow {
    const CrystalAppEntry *entry;
    uint16_t slot;
    size_t table_index;
};

struct InstalledRow {
    const char *id;
    CrystalApp *app;
};

std::vector<InstalledRow> s_installed;
std::deque<CrystalAppEntry> s_catalog;
std::deque<CrystalPackageManifest> s_package_manifests;
crystal_package_factory_t s_package_factory = nullptr;
ESP_Brookesia_Phone *s_phone = nullptr;
crystal_registry_removed_hook_t s_removed_hook = nullptr;

void sync_package_catalog()
{
    for (const auto &record : crystal_packages()) {
        bool found = false;
        for (const auto &entry : s_catalog) if (entry.available && record.manifest.id == entry.id) found = true;
        if (found) continue;
        CrystalAppEntry *reuse = nullptr;
        CrystalPackageManifest *manifest = nullptr;
        for (auto &entry : s_catalog) if (!entry.available && entry.origin == CRYSTAL_ORIGIN_PACKAGE) {
            for (auto &m : s_package_manifests) if (m.id == entry.id) { manifest = &m; break; }
            if (manifest) { reuse = &entry; break; }
        }
        if (manifest) *manifest = record.manifest;
        else { s_package_manifests.push_back(record.manifest); manifest = &s_package_manifests.back(); }
        CrystalAppEntry entry{manifest->id.c_str(), nullptr, true, record.slot,
                              CRYSTAL_ORIGIN_PACKAGE, manifest->name.c_str(), true};
        if (reuse) *reuse = entry;
        else s_catalog.push_back(entry);
    }
}

bool make_key(const char *id, char suffix, char *out, size_t out_size)
{
    if (id == nullptr || id[0] == '\0' || out == nullptr || out_size < 12) {
        return false;
    }
    uint32_t hash = 2166136261u;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(id); *p != '\0'; ++p) {
        hash ^= *p;
        hash *= 16777619u;
    }
    return snprintf(out, out_size, "r%08lx.%c",
                    static_cast<unsigned long>(hash), suffix) > 0;
}

template <typename T>
bool read_value(const char *id, char suffix, T *value)
{
    char key[12];
    size_t length = sizeof(*value);
    return value != nullptr && make_key(id, suffix, key, sizeof(key)) &&
           hal().storage != nullptr && hal().storage->get(key, value, &length) &&
           length == sizeof(*value);
}

template <typename T>
bool write_value(const char *id, char suffix, const T &value)
{
    char key[12];
    return make_key(id, suffix, key, sizeof(key)) && hal().storage != nullptr &&
           hal().storage->set(key, &value, sizeof(value));
}
}

size_t crystal_registry_installed_count()
{
    return s_installed.size();
}

size_t crystal_registry_catalog_count()
{
    return s_catalog.size();
}

const CrystalAppEntry *crystal_registry_catalog_entry(size_t index)
{
    return index < s_catalog.size() && s_catalog[index].available ? &s_catalog[index] : nullptr;
}

CrystalApp *crystal_registry_installed_app(size_t index)
{
    return index < s_installed.size() ? s_installed[index].app : nullptr;
}

const char *crystal_registry_installed_id(size_t index)
{
    return index < s_installed.size() ? s_installed[index].id : nullptr;
}

bool crystal_registry_enabled(const char *id, bool default_value)
{
    if (id) for (const auto &r : crystal_packages()) if (r.manifest.id == id) return r.enabled;
    uint8_t stored = 0;
    return read_value(id, 'e', &stored) ? stored != 0 : default_value;
}

uint16_t crystal_registry_slot(const char *id, uint16_t default_value)
{
    if (id) for (const auto &r : crystal_packages()) if (r.manifest.id == id) return r.slot;
    uint16_t stored = 0;
    return read_value(id, 's', &stored) ? stored : default_value;
}

bool crystal_registry_set_enabled(const char *id, bool enabled)
{
    if (id && enabled) for (const auto &row : s_installed)
        if (!strcmp(row.id, id) &&
            (row.app->lifecycle_state() == CrystalApp::LifecycleState::Installed ||
             row.app->lifecycle_state() == CrystalApp::LifecycleState::Destroyed) &&
            !row.app->resources().report().clean()) return false;
    if (id) for (const auto &r : crystal_packages()) if (r.manifest.id == id) return crystal_package_set_enabled(id, enabled);
    const uint8_t stored = enabled ? 1 : 0;
    const bool ok = write_value(id, 'e', stored);
    if (ok) {
        ESP_LOGI(TAG, "%s enabled=%d (applies next boot)", id, enabled ? 1 : 0);
    } else {
        ESP_LOGE(TAG, "failed to save enabled state: %s", id != nullptr ? id : "<null>");
    }
    return ok;
}

bool crystal_registry_set_slot(const char *id, uint16_t slot)
{
    const bool ok = [&] {
        if (id) for (const auto &r : crystal_packages())
            if (r.manifest.id == id) return crystal_package_set_slot(id, slot);
        return write_value(id, 's', slot);
    }();
    if (ok) {
        ESP_LOGI(TAG, "%s slot=%u (applies next boot)", id, static_cast<unsigned>(slot));
    } else {
        ESP_LOGE(TAG, "failed to save slot: %s", id != nullptr ? id : "<null>");
    }
    return ok;
}

bool crystal_registry_apply_changes(void)
{
#if CONFIG_CRYSTAL_MODE_KIOSK
    // The installed list is the fixed kiosk allowlist. Never merge writable
    // package records into the live launcher from a kiosk build.
    ESP_LOGI(TAG, "Ignoring live app catalog changes in kiosk mode");
    return false;
#else
    if (s_phone == nullptr) {
        ESP_LOGE(TAG, "Phone not set, cannot apply changes");
        return false;
    }

    sync_package_catalog();
    ESP_LOGI(TAG, "Applying registry changes live");
    bool ok = true;
    for (const CrystalAppEntry &entry : s_catalog) {
        if (!entry.available) continue;
        if (!crystal_registry_enabled(entry.id, entry.default_enabled)) continue;

        bool installed = false;
        for (const InstalledRow &row : s_installed) {
            if (row.id != nullptr && strcmp(row.id, entry.id) == 0) {
                installed = true;
                break;
            }
        }
        if (installed) continue;

        ESP_LOGI(TAG, "Installing %s", entry.id);
        CrystalApp *app = crystal_registry_create_app(&entry);
        if (app == nullptr || s_phone->installApp(app) < 0) {
            ESP_LOGE(TAG, "install failed: %s", entry.id);
            delete app;
            ok = false;
            continue;
        }
        const uint16_t slot = crystal_registry_slot(entry.id, entry.default_slot);
        auto insert_at = s_installed.end();
        for (auto it = s_installed.begin(); it != s_installed.end(); ++it) {
            const CrystalAppEntry *existing = nullptr;
            for (const CrystalAppEntry &candidate : s_catalog) {
                if (candidate.id != nullptr && it->id != nullptr && strcmp(candidate.id, it->id) == 0) {
                    existing = &candidate;
                    break;
                }
            }
            if (existing != nullptr &&
                    slot < crystal_registry_slot(existing->id, existing->default_slot)) {
                insert_at = it;
                break;
            }
        }
        s_installed.insert(insert_at, {entry.id, app});
        ESP_LOGI(TAG, "Applied %s live at slot %u", entry.id, static_cast<unsigned>(slot));
    }
    return ok;
#endif
}

void crystal_registry_refresh_catalog(void)
{
    sync_package_catalog();
}

bool crystal_registry_install(ESP_Brookesia_Phone *phone,
                              const CrystalAppEntry *entries, size_t count)
{
    if (phone == nullptr || (entries == nullptr && count != 0)) {
        return false;
    }

    s_phone = phone;
    crystal_app_set_cleanup_hook([](CrystalApp *app) {
        CrystalCleanupReport report;
        if (crystal_app_verify_cleanup(app->resources(), &report)) return;
        for (const auto &row : s_installed) if (row.app == app) {
            (void)crystal_registry_set_enabled(row.id, false);
            ESP_LOGE(TAG, "%s disabled: tasks=%zu timers=%zu queues=%zu heap=%zu objects=%zu",
                     row.id, report.tasks, report.timers, report.queues, report.heap_bytes, report.objects);
            break;
        }
    });

    // Validate the entire table before publishing it, including disabled apps.
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].id == nullptr || entries[i].id[0] == '\0' || entries[i].factory == nullptr) {
            ESP_LOGE(TAG, "invalid app table entry at index %u", static_cast<unsigned>(i));
            return false;
        }
    }
    s_catalog.clear();
    s_package_manifests.clear();
#if CONFIG_CRYSTAL_MODE_KIOSK
    if (count != 1 || entries[0].origin != CRYSTAL_ORIGIN_BUILTIN || !entries[0].available) {
        ESP_LOGE(TAG, "Kiosk registry requires exactly one available firmware-owned app");
        return false;
    }
    s_catalog.push_back(entries[0]);
#else
    if (count != 0) s_catalog.assign(entries, entries + count);
    sync_package_catalog();
#endif
    s_installed.clear();
    std::vector<RegistryRow> enabled;
    enabled.reserve(count);
    for (size_t i = 0; i < s_catalog.size(); ++i) {
        const CrystalAppEntry &entry = s_catalog[i];
#if CONFIG_CRYSTAL_MODE_KIOSK
        // Kiosk authority is the build-selected firmware factory; user-editable
        // NVS enable/order flags and writable package records cannot override it.
        enabled.push_back({&entry, 0, i});
#else
        if (!crystal_registry_enabled(entry.id, entry.default_enabled)) {
            ESP_LOGI(TAG, "disabled: %s", entry.id);
            continue;
        }
        enabled.push_back({&entry, crystal_registry_slot(entry.id, entry.default_slot), i});
#endif
    }

    std::stable_sort(enabled.begin(), enabled.end(), [](const RegistryRow &a, const RegistryRow &b) {
        if (a.slot != b.slot) {
            return a.slot < b.slot;
        }
        return a.table_index < b.table_index;
    });

    bool ok = true;
    for (const RegistryRow &row : enabled) {
        CrystalApp *app = crystal_registry_create_app(row.entry);
        if (app == nullptr || phone->installApp(app) < 0) {
            ESP_LOGE(TAG, "install failed: %s", row.entry->id);
            delete app;
            // An unsupported/damaged package must not prevent the OS booting.
            if (row.entry->origin == CRYSTAL_ORIGIN_PACKAGE) (void)crystal_package_set_enabled(row.entry->id, false);
            else ok = false;
            continue;
        }
        s_installed.push_back({row.entry->id, app});
        ESP_LOGI(TAG, "installed: %s (slot %u)", row.entry->id,
                 static_cast<unsigned>(row.slot));
    }
    return ok;
}

void crystal_registry_set_package_factory(crystal_package_factory_t factory) { s_package_factory = factory; }
void crystal_registry_set_removed_hook(crystal_registry_removed_hook_t hook) { s_removed_hook = hook; }

CrystalApp *crystal_registry_create_app(const CrystalAppEntry *entry)
{
    if (!entry || !entry->available) return nullptr;
    if (entry->origin == CRYSTAL_ORIGIN_BUILTIN) return entry->factory ? entry->factory() : nullptr;
    for (const auto &r : crystal_packages()) if (r.manifest.id == entry->id && s_package_factory) {
        // Brookesia retains name/icon pointers. Supply the catalog's stable
        // manifest copy, never the store vector which can move on install.
        const CrystalPackageManifest *manifest = nullptr;
        for (auto it = s_package_manifests.rbegin(); it != s_package_manifests.rend(); ++it)
            if (it->id == r.manifest.id) { manifest = &*it; break; }
        if (!manifest) return nullptr;
        CrystalApp *app = s_package_factory(*manifest);
        if (app && !app->bindPackage(r.manifest.id.c_str(), size_t(r.manifest.memory_kb) * 1024, r.manifest.worker_threads)) {
            delete app;
            return nullptr;
        }
        return app;
    }
    return nullptr;
}

bool crystal_registry_uninstall_package(const char *id)
{
    if (!id || !s_phone) return false;
    auto installed = std::find_if(s_installed.begin(), s_installed.end(),
        [&](const InstalledRow &row) { return strcmp(row.id, id) == 0; });
    auto catalog = std::find_if(s_catalog.begin(), s_catalog.end(),
        [&](const CrystalAppEntry &entry) { return entry.available && strcmp(entry.id, id) == 0; });
    if (catalog == s_catalog.end() || catalog->origin != CRYSTAL_ORIGIN_PACKAGE) return false;
    bool another_enabled = false;
    for (const auto &entry : s_catalog) if (entry.available && strcmp(entry.id, id) &&
        crystal_registry_enabled(entry.id, entry.default_enabled)) another_enabled = true;
    if (!another_enabled) return false;
    if (installed != s_installed.end()) {
        auto *app = installed->app;
        auto &manager = s_phone->getManager();
        auto running = [&]() {
            for (uint8_t i = 0; i < manager.getRunningAppCount(); ++i)
                if (manager.getRunningAppByIdenx(i) == app) return true;
            return false;
        };
        if (running()) {
            ESP_Brookesia_CoreAppEventData_t event = {app->getId(), ESP_BROOKESIA_CORE_APP_EVENT_TYPE_STOP, nullptr};
            if (!s_phone->sendAppEvent(&event) || running()) return false;
        }
        CrystalCleanupReport report;
        if (!crystal_app_verify_cleanup(app->resources(), &report)) {
            std::string error;
            (void)crystal_package_remove(id, false, &error);
            ESP_LOGE(TAG, "%s", error.c_str());
            return false;
        }
        if (!s_phone->uninstallApp(app)) return false;
        delete app;
        const size_t removed_index = static_cast<size_t>(installed - s_installed.begin());
        s_installed.erase(installed);
        if (s_removed_hook != nullptr) s_removed_hook(removed_index);
    }
    std::string error;
    if (!crystal_package_remove(id, true, &error)) {
        ESP_LOGE(TAG, "%s", error.c_str());
        return false;
    }
    // Keep catalog addresses valid for Settings callbacks until next boot.
    catalog->available = false;
    return true;
}
