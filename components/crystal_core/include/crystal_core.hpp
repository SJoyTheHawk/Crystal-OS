/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include "esp_event.h"

ESP_EVENT_DECLARE_BASE(CRYSTAL_NETWORK_EVENT);
enum crystal_network_event_id_t {
    CRYSTAL_NETWORK_CONNECTED,
    CRYSTAL_NETWORK_DISCONNECTED,
};

enum crystal_evt_t : uint8_t {
    UI_EVT_WIFI_GOT_IP,
    UI_EVT_WIFI_DISCONNECTED,
    UI_EVT_WIFI_SCAN_DONE,
    UI_EVT_WIFI_CONNECT_FAILED,
    UI_EVT_WIFI_CONNECTING,
    UI_EVT_TIME_SYNCED,
    UI_EVT_TIMER_EXPIRED,
    UI_EVT_BATTERY,
    UI_EVT_TOAST,
    UI_EVT_WEATHER, // Reserved legacy value; no global Weather dispatch.
    UI_EVT_CRASH_RECOVERED,
    UI_EVT_OTA_CHANGED,
    UI_EVT_OTA_ROLLED_BACK,
    UI_EVT_OTA_SUCCEEDED,
    UI_EVT_CONTROL_START,
    UI_EVT_CONTROL_ACTION,
    UI_EVT_NETWORK_CHANGED,
};

enum crystal_control_action_kind_t : uint8_t {
    CRYSTAL_CONTROL_ACTION_LAUNCH = 1,
    CRYSTAL_CONTROL_ACTION_UNINSTALL,
    CRYSTAL_CONTROL_ACTION_CLEAR_DATA,
};

struct CrystalControlAction {
    uint8_t kind;
    char id[56];
};

struct CrystalWeatherReading {
    int16_t temperature_c10;
    uint8_t humidity;
    uint8_t weather_code;
    uint16_t wind_kmh10;
    int32_t fetched_at;
    bool success;
    char city[24];
};

struct CrystalTimerState {
    bool running;
    bool paused;
    uint32_t duration_seconds;
    uint32_t remaining_seconds;
    time_t end_at;
};

bool crystal_ui_post(crystal_evt_t type, const void *data = nullptr, size_t len = 0);
// C-compatible bridge for background C workers that need to wake the LVGL task.
extern "C" bool crystal_ui_post_ota_changed(void);

void crystal_shell_control_action_event(const CrystalControlAction *action);

bool crystal_weather_set_location(double latitude, double longitude, const char *city);
void crystal_weather_set_automatic(bool automatic);
bool crystal_weather_location_automatic();
bool crystal_location_get(double *latitude, double *longitude, char *city, size_t city_size);

// Cached configuration only; these APIs never initiate network requests.
struct CrystalLocationSnapshot {
    double latitude;
    double longitude;
    char city[24];
    bool automatic;
    bool resolved;
    uint32_t revision;
};
CrystalLocationSnapshot crystal_location_snapshot();
// Returns false if settings changed while an automatic lookup was in flight.
bool crystal_location_accept(uint32_t revision, double latitude, double longitude, const char *city);

// Called by the gesture arbiter on touch-down. Returns true exactly when that
// touch must wake the display without being delivered as an app interaction.
bool crystal_core_consume_wake_touch();
void crystal_core_wake_display();

// Loads timezone and accepts retained system time or restores the board RTC before UI startup.
void crystal_time_init();
// Ready state is OS-owned (RTC, SNTP or manual clock setup). Subscribe/off must
// run on the LVGL task. Notifications, including replay for an already-ready
// clock, run on a later UI dispatch; never on an SNTP/network worker.
using crystal_time_ready_cb_t = void (*)(void *context);
// Network readiness means a Wi-Fi/Ethernet IPv4 route, not Internet reachability.
// Register/unregister on the LVGL task; initial state replays asynchronously.
using crystal_net_change_cb_t = void (*)(void *context, bool connected);
bool crystal_net_is_ready();
uint32_t crystal_net_subscribe(crystal_net_change_cb_t callback, void *context);
bool crystal_net_unsubscribe(uint32_t subscription);

bool crystal_time_is_ready();
uint32_t crystal_time_subscribe_ready(crystal_time_ready_cb_t callback, void *context);
bool crystal_time_unsubscribe_ready(uint32_t subscription);

// LVGL-task-only toast bridge for package runtimes and OS-owned services.
void crystal_core_show_toast(const char *message);

// Applies local time to the system clock and the board's RTC.
bool crystal_time_set(const struct tm *local_time);
bool crystal_timezone_apply(const char *posix);
bool crystal_time_format_24();
void crystal_time_set_format_24(bool enabled);
bool crystal_time_auto_enabled();
void crystal_time_set_auto(bool enabled);
int32_t crystal_time_last_sync();

uint16_t crystal_power_dim_seconds();
uint16_t crystal_power_off_seconds();
uint8_t crystal_power_dim_level();
bool crystal_power_saving_enabled();
// Master switch for the dim and screen-off timeouts. Off holds the panel at the
// user's brightness regardless of the configured timeouts, which are retained so
// switching back on restores them.
bool crystal_power_auto_dim_enabled();
void crystal_power_set_auto_dim(bool enabled);
void crystal_power_set_dim_seconds(uint16_t seconds);
void crystal_power_set_off_seconds(uint16_t seconds);
void crystal_power_set_dim_level(uint8_t level);
void crystal_power_set_saving(bool enabled);
void crystal_brightness_set(uint8_t level);
uint8_t crystal_brightness_level();
// Persistent developer preference; applies at the next Lua invocation.
uint32_t crystal_lua_callback_timeout_seconds();
bool crystal_lua_set_extended_timeout(bool enabled);

bool crystal_sound_alerts_enabled();
void crystal_sound_set_alerts(bool enabled);
bool crystal_battery_cached(int *percent, bool *charging);

bool crystal_timer_start(uint32_t duration_seconds);
bool crystal_timer_restore(time_t end_at, uint32_t paused_remaining, uint32_t duration_seconds);
bool crystal_timer_pause();
bool crystal_timer_resume();
void crystal_timer_reset();
CrystalTimerState crystal_timer_state();
void crystal_stopwatch_set_running(bool running);

using crystal_clock_update_cb_t = void (*)(void *context, int hour, int minute, bool is_pm, bool format24);
using crystal_connectivity_update_cb_t = void (*)(void *context, bool wifi_connected);
using crystal_battery_update_cb_t = void (*)(void *context, int percent, bool charging);

// Must be called while the LVGL lock is held, after the phone has begun.
bool crystal_core_init(void *display, crystal_clock_update_cb_t clock_update,
                       crystal_connectivity_update_cb_t connectivity_update,
                       crystal_battery_update_cb_t battery_update, void *status_context);

// Release background startup after the first frame is rendered and visible.
// Call after crystal_core_init(), outside the LVGL lock.
void crystal_core_start_services();
