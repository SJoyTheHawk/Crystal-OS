/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string>

#include "esp_brookesia.hpp"
#include "crystal_resources.hpp"
#include "crystal_buttons.hpp"

// Returns true when the shell dismissed a layer of its own and the app should
// stay open. crystal_app cannot call crystal_shell directly because the shell
// already depends on crystal_app, so the shell installs this hook at init.
using crystal_shell_back_hook_t = bool (*)();
void crystal_app_set_shell_back_hook(crystal_shell_back_hook_t hook);
class CrystalApp;
using crystal_app_cleanup_hook_t = void (*)(CrystalApp *app);
void crystal_app_set_cleanup_hook(crystal_app_cleanup_hook_t hook);
using crystal_app_log_hook_t = void (*)(const char *app_id, const char *line);
void crystal_app_set_log_hook(crystal_app_log_hook_t hook);

class CrystalState final {
public:
    explicit CrystalState(const char *app_name, bool package = false);

    bool get(const char *key, void *value, size_t *length) const;
    bool set(const char *key, const void *value, size_t length);
    bool erase(const char *key);
    // Erase persisted NVS keys under this instance's app-name prefix. An empty
    // prefix namespace is a successful no-op. False means a storage error;
    // some keys may already have been erased. Stop app writes before calling;
    // this does not reset live app objects or service-owned state.
    bool clear();
    bool get_u32(const char *key, uint32_t *value) const;
    bool set_u32(const char *key, uint32_t value);

private:
    bool make_key(const char *key, std::string *out) const;
    std::string prefix_;
    bool package_ = false;
};

class CrystalApp : public ESP_Brookesia_PhoneApp {
public:
    enum class LifecycleState : uint8_t {
        Installed,
        Created,
        Started,
        Resumed,
        Paused,
        Destroyed,
    };

    CrystalApp(const char *name, const void *launcher_icon = nullptr);
    ~CrystalApp() override = default;

    CrystalState &state() { return state_; }
    const CrystalState &state() const { return state_; }
    CrystalResources &resources() { return resources_; }
    const CrystalResources &resources() const { return resources_; }
    CrystalButtons &buttons() { return buttons_; }
    // Bind only before install/launch. Builtin namespaces remain compatible.
    bool bindPackage(const char *id, size_t memory_bytes, unsigned workers);
    const std::string &packageId() const { return package_id_; }
    bool trackObject(lv_obj_t *object);
    // Complexity-based warning budget, not a launch timeout (plan §6.8).
    void setStartupBudget(uint32_t milliseconds) { startup_budget_ms_ = milliseconds; }
    // LVGL task only, after the manager stops the app. Resets retained state
    // and clears the constructor-name namespace, never the registry ID.
    bool clearData();
    LifecycleState lifecycle_state() const { return lifecycle_state_; }

protected:
    bool init() final;
    bool deinit() final;
    bool run() final;
    bool pause() final;
    bool resume() final;
    bool close() final;
    bool back() final;

    // No onInstall()/onUninstall(): Android has no such hook, and the name
    // misdescribed what it did. Once-per-boot setup now belongs in onCreate(),
    // guarded by the app if it must not repeat on every launch.
    //
    // Six Android lifecycle hooks are declared. v1 dispatches onCreate, onPause,
    // onResume, and onDestroy (plus onBack). onStart/onStop are reserved: cards are
    // opened and closed by swipes with nothing in between, so there is no event
    // to map them to yet. They stay wired so adding one later is additive
    // rather than an ABI break.
    virtual bool onCreate() { return true; }
    virtual bool onStart() { return true; }
    virtual bool onPause() { return true; }
    virtual bool onResume() { return true; }
    virtual bool onStop() { return true; }
    virtual bool onDestroy() { return true; }
    virtual bool onBack();
    // Stop service writers and discard fields before the NVS clear attempt.
    virtual void onClearData() {}

private:
    bool is_active() const;

    std::string app_name_;
    CrystalState state_;
    CrystalResources resources_;
    CrystalButtons buttons_;
    std::string package_id_;
    LifecycleState lifecycle_state_ = LifecycleState::Destroyed;
    uint32_t startup_budget_ms_ = 80;
};
