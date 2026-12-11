/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "crystal_kiosk_recovery.hpp"
#include "crystal_kiosk_policy.hpp"
#include "crystal_app.hpp"
#include "crystal_shell.hpp"
#include "crystal_boot_screen.hpp"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs.h"
#include "lvgl.h"
#include <time.h>
#include <stdlib.h>

namespace {
constexpr const char *kNamespace = "kiosk_boot";
constexpr const char *kKey = "record";
constexpr const char *TAG = "kiosk_recovery";
CrystalKioskBootRecord s_record;
bool s_restricted = false;
bool s_healthy = false;
ESP_Brookesia_Phone *s_phone = nullptr;
CrystalApp *s_app = nullptr;
lv_obj_t *s_cover = nullptr;
lv_obj_t *s_message = nullptr;
uint32_t s_started = 0;

int64_t epoch_now()
{
    const time_t epoch = time(nullptr);
    return epoch >= 1577836800 ? static_cast<int64_t>(epoch) : 0;
}

bool save_record()
{
    nvs_handle_t handle;
    if (nvs_open(kNamespace, NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t error = nvs_set_blob(handle, kKey, &s_record, sizeof(s_record));
    if (error == ESP_OK) error = nvs_commit(handle);
    nvs_close(handle);
    return error == ESP_OK;
}

bool cover(const char *message)
{
    if (s_cover != nullptr) { lv_label_set_text(s_message, message); return true; }
    s_cover = lv_obj_create(lv_layer_top());
    if (s_cover == nullptr) return false;
    lv_obj_remove_style_all(s_cover);
    lv_obj_set_size(s_cover, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_cover, lv_color_hex(0x101418), 0);
    lv_obj_set_style_bg_opa(s_cover, LV_OPA_COVER, 0);
    lv_obj_add_flag(s_cover, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(s_cover, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    auto *label = lv_label_create(s_cover);
    if (label == nullptr) { lv_obj_del(s_cover); s_cover = nullptr; return false; }
    lv_label_set_text(label, message);
    lv_obj_set_width(label, LV_PCT(84));
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_color(label, lv_color_hex(0xf2f4f7), 0);
    lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(label);
    s_message = label;
    // Create the opaque replacement before dismissing the startup overlay.
    crystal_boot_screen_dismiss();
    lv_obj_move_foreground(s_cover);
    return true;
}

void foreground_lost()
{
    if (s_restricted || s_phone == nullptr || s_app == nullptr ||
            s_phone->getManager().getActiveApp() == s_app) return;
    s_restricted = true;
    crystal_shell_admin_session_end();
    ESP_LOGE(TAG, "Fixed kiosk app left foreground; restarting in one second");
    if (!cover("Application interrupted\n\nRestarting application...")) abort();
    s_record.explicit_fault = true;
    s_record.last_failure_epoch = epoch_now();
    if (!save_record()) {
        ESP_LOGE(TAG, "Cannot persist restart state; staying restricted");
        (void)cover("Application unavailable\n\nThis device needs service.");
        return;
    }
    auto *timer = lv_timer_create([](lv_timer_t *) { esp_restart(); }, 1000, nullptr);
    if (timer == nullptr) {
        ESP_LOGE(TAG, "Cannot schedule restart; staying restricted");
        (void)cover("Application unavailable\n\nThis device needs service.");
        return;
    }
    lv_timer_set_repeat_count(timer, 1);
}

void app_event(lv_event_t *) { foreground_lost(); }

void health_timer(lv_timer_t *timer)
{
    foreground_lost();
    if (s_restricted) { lv_timer_pause(timer); return; }
    if (s_healthy) return;
    if (crystal_kiosk_policy_healthy(s_record, lv_tick_elaps(s_started))) {
        if (!save_record()) {
            ESP_LOGE(TAG, "Could not clear kiosk failure count; staying restricted");
            if (!crystal_kiosk_restrict("Cannot persist healthy kiosk state")) abort();
            return;
        }
        s_healthy = true;
        ESP_LOGI(TAG, "Fixed app healthy for 60 seconds; failure count cleared");
        // Keep monitoring the active app after the grace period.
    }
}
}

void crystal_kiosk_boot_begin()
{
    nvs_handle_t handle;
    esp_err_t error = nvs_open(kNamespace, NVS_READWRITE, &handle);
    if (error != ESP_OK) { s_restricted = true; return; }
    size_t length = sizeof(s_record);
    error = nvs_get_blob(handle, kKey, &s_record, &length);
    nvs_close(handle);
    if (error == ESP_ERR_NVS_NOT_FOUND || (error == ESP_OK && length != sizeof(s_record))) s_record = {};
    else if (error != ESP_OK) { s_restricted = true; return; }
    const esp_reset_reason_t reason = esp_reset_reason();
    const bool cold = reason == ESP_RST_POWERON || reason == ESP_RST_EXT;
    const bool fault = reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT ||
                       reason == ESP_RST_TASK_WDT || reason == ESP_RST_WDT;
    crystal_kiosk_policy_boot(s_record, esp_app_get_description()->app_elf_sha256,
                             cold, fault, static_cast<uint32_t>(reason), epoch_now());
    s_restricted = s_record.restricted || !save_record();
    ESP_LOGI(TAG, "Kiosk boot: failures=%lu/%lu restricted=%d reset=%d",
             static_cast<unsigned long>(s_record.failures),
             static_cast<unsigned long>(kCrystalKioskFailureLimit), s_restricted, reason);
}

bool crystal_kiosk_recovery_required() { return s_restricted; }

bool crystal_kiosk_restrict(const char *reason)
{
    ESP_LOGE(TAG, "Restricted kiosk recovery: %s", reason);
    s_restricted = true;
    crystal_shell_admin_session_end();
    s_record.restricted = true;
    (void)save_record();
    return cover("Application unavailable\n\nThis device needs service.");
}

bool crystal_kiosk_watch_app(ESP_Brookesia_Phone *phone, CrystalApp *app)
{
    if (phone == nullptr || app == nullptr || phone->getManager().getActiveApp() != app) return false;
    s_phone = phone;
    s_app = app;
    s_started = lv_tick_get();
    // Manager callbacks run first. Cover the launcher in the same event before
    // LVGL can render it if an app closes or navigation pauses the fixed app.
    if (!phone->registerAppEventCallback(app_event, nullptr) ||
            !phone->registerNavigateEventCallback(app_event, nullptr)) return false;
    return lv_timer_create(health_timer, 20, nullptr) != nullptr;
}
