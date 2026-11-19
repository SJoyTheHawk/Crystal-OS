/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "dev_diagnostics.hpp"
#include "crystal_ui_metrics.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
constexpr unsigned kPoints = 60;
constexpr uint32_t kBlue = 0x087bdb, kGreen = 0x22a67a;
void label_text(lv_obj_t *label, const char *text) {
    if (std::strcmp(lv_label_get_text(label), text)) lv_label_set_text(label, text);
}
#if CONFIG_ESP_NETIF_REPORT_DATA_TRAFFIC
// Static lifetime avoids callbacks retaining an app pointer during close.
portMUX_TYPE s_network_lock = portMUX_INITIALIZER_UNLOCKED;
esp_netif_t *s_interfaces[2]{};
uint64_t s_bytes[2]{};
void traffic(void *, esp_event_base_t, int32_t, void *data) {
    const auto *event = static_cast<const ip_event_tx_rx_t *>(data);
    portENTER_CRITICAL(&s_network_lock);
    for (unsigned i = 0; i < 2; ++i)
        if (event->esp_netif == s_interfaces[i]) s_bytes[i] += event->len;
    portEXIT_CRITICAL(&s_network_lock);
}
#endif
}
struct DevDiagnostics::State {
    static void *operator new(size_t size, const std::nothrow_t &) noexcept {
        return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    static void operator delete(void *p) noexcept { heap_caps_free(p); }
    static void operator delete(void *p, const std::nothrow_t &) noexcept { heap_caps_free(p); }
    bool active = false;
    unsigned tab = 0;
    int64_t last_us = 0;
    CrystalDrawMetrics draw{};
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    static constexpr unsigned kTasks = 96;
    TaskStatus_t tasks[kTasks]{};
    struct Previous { TaskHandle_t handle = nullptr; UBaseType_t number = 0; configRUN_TIME_COUNTER_TYPE runtime = 0; };
    Previous previous[kTasks]{};
    unsigned previous_count = 0;
    configRUN_TIME_COUNTER_TYPE total = 0;
#endif
#if CONFIG_ESP_NETIF_REPORT_DATA_TRAFFIC
    esp_event_handler_instance_t handler = nullptr;
    esp_netif_t *interfaces[2]{};
    uint64_t bytes[2]{};
#endif
};

DevDiagnostics::DevDiagnostics(lv_obj_t *parent)
{
    state_ = new (std::nothrow) State;
    if (!state_) return;
    root_ = lv_obj_create(parent);
    lv_obj_set_size(root_, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_set_style_border_width(root_, 0, 0);
    lv_obj_set_style_bg_color(root_, lv_color_hex(0xf2f3f5), 0);
    lv_obj_clear_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
    tabs_ = lv_tabview_create(root_, LV_DIR_TOP, 48);
    // Select tabs with their buttons; never move them during a card pull.
    lv_obj_clear_flag(lv_tabview_get_content(tabs_), LV_OBJ_FLAG_SCROLLABLE);
    const char *names[] = {"Memory", "CPU", "Network", "Redraw"};
    const char *help[] = {"Free heap (%) - blue: internal, green: PSRAM",
        "Task CPU (% of total device capacity) - top task history",
        "Observed RX + TX (KiB/s) - blue: Wi-Fi, green: Ethernet",
        "Average LVGL redraw time (ms) - not panel FPS"};
    for (unsigned i = 0; i < 4; ++i) {
        auto *page = lv_tabview_add_tab(tabs_, names[i]);
        lv_obj_set_style_pad_all(page, 20, 0);
        lv_obj_set_style_pad_row(page, 12, 0);
        lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
        auto *caption = lv_label_create(page);
        lv_obj_set_width(caption, LV_PCT(100));
        lv_label_set_text(caption, help[i]);
        lv_obj_set_style_text_font(caption, &lv_font_montserrat_16, 0);
        charts_[i] = lv_chart_create(page);
        lv_obj_set_size(charts_[i], LV_PCT(100), 180);
        lv_chart_set_type(charts_[i], LV_CHART_TYPE_LINE);
        lv_chart_set_point_count(charts_[i], kPoints);
        lv_chart_set_range(charts_[i], LV_CHART_AXIS_PRIMARY_Y, 0, i < 2 ? 100 : 50);
        lv_obj_set_style_size(charts_[i], 0, LV_PART_INDICATOR);
        series_[i][0] = lv_chart_add_series(charts_[i], lv_color_hex(kBlue), LV_CHART_AXIS_PRIMARY_Y);
        lv_chart_set_all_value(charts_[i], series_[i][0], LV_CHART_POINT_NONE);
        if (i == 0 || i == 2) {
            series_[i][1] = lv_chart_add_series(charts_[i], lv_color_hex(kGreen), LV_CHART_AXIS_PRIMARY_Y);
            lv_chart_set_all_value(charts_[i], series_[i][1], LV_CHART_POINT_NONE);
        }
        labels_[i] = lv_label_create(page);
        lv_obj_set_width(labels_[i], LV_PCT(100));
        lv_obj_set_style_text_font(labels_[i], &lv_font_montserrat_16, 0);
        lv_label_set_text(labels_[i], "Select this tab to sample. History: 60 samples, 1 second apart.");
    }
    lv_obj_add_event_cb(tabs_, changed, LV_EVENT_VALUE_CHANGED, this);
}

DevDiagnostics::~DevDiagnostics()
{
    set_active(false);
    delete state_;
}
void DevDiagnostics::tick(lv_timer_t *timer) { static_cast<DevDiagnostics *>(timer->user_data)->sample(); }
void DevDiagnostics::changed(lv_event_t *event)
{
    auto *self = static_cast<DevDiagnostics *>(lv_event_get_user_data(event));
    if (lv_event_get_target(event) != self->tabs_) return;
    self->stop_network();
    self->state_->last_us = 0;
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    self->state_->previous_count = 0;
#endif
    // A gap marks a discontinuity rather than joining nonadjacent samples.
    self->state_->tab = lv_tabview_get_tab_act(self->tabs_);
    if (self->state_->tab >= 4) return;
    for (auto *series : self->series_[self->state_->tab])
        if (series) lv_chart_set_next_value(self->charts_[self->state_->tab], series, LV_CHART_POINT_NONE);
    if (self->state_->active) self->sample();
}
void DevDiagnostics::set_active(bool active)
{
    if (!state_ || !root_) return;
    if (!active) {
        if (timer_) lv_timer_del(timer_);
        timer_ = nullptr;
        stop_network();
    }
    state_->active = active;
    state_->last_us = 0;
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
    state_->previous_count = 0;
#endif
    if (active && !timer_) {
        for (auto *series : series_[state_->tab])
            if (series) lv_chart_set_next_value(charts_[state_->tab], series, LV_CHART_POINT_NONE);
        sample();
        timer_ = lv_timer_create(tick, 1000, this);
        if (!timer_) label_text(labels_[state_->tab], "Could not start diagnostics timer.");
    }
}
void DevDiagnostics::stop_network()
{
#if CONFIG_ESP_NETIF_REPORT_DATA_TRAFFIC
    if (!state_) return;
    for (auto *netif : state_->interfaces) if (netif) (void)esp_netif_tx_rx_event_disable(netif);
    if (state_->handler) (void)esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_TX_RX, state_->handler);
    state_->handler = nullptr;
    portENTER_CRITICAL(&s_network_lock);
    for (unsigned i = 0; i < 2; ++i) { s_interfaces[i] = nullptr; s_bytes[i] = 0; }
    portEXIT_CRITICAL(&s_network_lock);
    for (unsigned i = 0; i < 2; ++i) { state_->interfaces[i] = nullptr; state_->bytes[i] = 0; }
#endif
}
void DevDiagnostics::sample()
{
    const unsigned tab = state_->tab;
    if (tab >= 4) return;
    const int64_t now = esp_timer_get_time();
    const int64_t elapsed = state_->last_us ? now - state_->last_us : 0;
    state_->last_us = now;
    char text[768]{};
    if (tab == 0) {
        const unsigned caps[] = {MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT};
        size_t free[2]{}, total[2]{};
        for (unsigned i = 0; i < 2; ++i) {
            free[i] = heap_caps_get_free_size(caps[i]); total[i] = heap_caps_get_total_size(caps[i]);
            lv_chart_set_next_value(charts_[0], series_[0][i], total[i] ? free[i] * 100 / total[i] : LV_CHART_POINT_NONE);
        }
        std::snprintf(text, sizeof(text), "Internal: %zu / %zu KiB free\nPSRAM: %zu / %zu KiB free\nLargest internal block: %zu KiB\nScale: 0-100%% free; history: 60 samples",
            free[0]/1024, total[0]/1024, free[1]/1024, total[1]/1024, heap_caps_get_largest_free_block(caps[0])/1024);
    } else if (tab == 1) {
#if CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS
        configRUN_TIME_COUNTER_TYPE total = 0;
        const unsigned count = uxTaskGetSystemState(state_->tasks, State::kTasks, &total);
        if (!count) {
            state_->previous_count = 0;
            label_text(labels_[1], "Task snapshot unavailable (capacity: 96)."); return;
        }
        const auto delta = total - state_->total;
        struct Row { UBaseType_t number; unsigned percent; };
        Row rows[State::kTasks]{};
        unsigned matches = 0;
        if (state_->previous_count && delta && elapsed > 0) {
            for (unsigned i = 0; i < count; ++i) {
                const auto &task = state_->tasks[i];
                for (unsigned j = 0; j < state_->previous_count; ++j) {
                    const auto &previous = state_->previous[j];
                    if (task.xHandle == previous.handle && task.xTaskNumber == previous.number) {
                        const auto runtime = task.ulRunTimeCounter - previous.runtime;
                        const auto percent = static_cast<unsigned>(std::min<uint64_t>(100, uint64_t(runtime) * 100 / delta / portNUM_PROCESSORS));
                        rows[matches++] = {task.xTaskNumber, percent}; break;
                    }
                }
            }
        }
        std::sort(rows, rows + matches, [](const Row &a, const Row &b) { return a.percent > b.percent; });
        size_t used = std::snprintf(text, sizeof(text), "%u tasks; total device capacity = 100%%\nIDs include idle tasks; new tasks need two samples.\n", count);
        for (unsigned i = 0; i < std::min(matches, 6u); ++i)
            used += std::snprintf(text + used, sizeof(text) - used, "Task %-6u  %u%%\n", unsigned(rows[i].number), rows[i].percent);
        lv_chart_set_next_value(charts_[1], series_[1][0], matches ? rows[0].percent : LV_CHART_POINT_NONE);
        for (unsigned i = 0; i < count; ++i)
            state_->previous[i] = {state_->tasks[i].xHandle, state_->tasks[i].xTaskNumber, state_->tasks[i].ulRunTimeCounter};
        state_->previous_count = count; state_->total = total;
#else
        std::snprintf(text, sizeof(text), "Task profiling unavailable in this build. Enable FreeRTOS run-time statistics.");
#endif
    } else if (tab == 2) {
#if CONFIG_ESP_NETIF_REPORT_DATA_TRAFFIC
        if (!state_->handler && esp_event_handler_instance_register(IP_EVENT, IP_EVENT_TX_RX, traffic, nullptr, &state_->handler) != ESP_OK) {
            label_text(labels_[2], "Traffic sampler could not start."); return;
        }
        const char *keys[] = {"WIFI_STA_DEF", "ETH_DEF"};
        unsigned rates[2]{};
        for (unsigned i = 0; i < 2; ++i) {
            bool fresh = false;
            if (!state_->interfaces[i]) {
                auto *netif = esp_netif_get_handle_from_ifkey(keys[i]);
                if (netif) {
                    portENTER_CRITICAL(&s_network_lock);
                    s_interfaces[i] = netif; s_bytes[i] = 0;
                    portEXIT_CRITICAL(&s_network_lock);
                    if (esp_netif_tx_rx_event_enable(netif) == ESP_OK) { state_->interfaces[i] = netif; fresh = true; }
                }
            }
            portENTER_CRITICAL(&s_network_lock);
            const uint64_t bytes = s_bytes[i];
            portEXIT_CRITICAL(&s_network_lock);
            if (elapsed > 0 && !fresh) rates[i] = (bytes - state_->bytes[i]) * 1000000 / elapsed / 1024;
            state_->bytes[i] = bytes;
            lv_chart_set_next_value(charts_[2], series_[2][i], !elapsed || fresh || !state_->interfaces[i] ? LV_CHART_POINT_NONE : std::min(rates[i], 32766u));
        }
        lv_chart_set_range(charts_[2], LV_CHART_AXIS_PRIMARY_Y, 0, 32766);
        // Rescale using the retained window, so older peaks remain visible.
        unsigned peak = 10;
        for (auto *series : series_[2]) for (unsigned p = 0; p < kPoints; ++p)
            if (series->y_points[p] != LV_CHART_POINT_NONE) peak = std::max(peak, unsigned(series->y_points[p]));
        lv_chart_set_range(charts_[2], LV_CHART_AXIS_PRIMARY_Y, 0, std::min(32766u, peak + peak / 5));
        std::snprintf(text, sizeof(text), "Wi-Fi: %u KiB/s%s\nEthernet: %u KiB/s%s\nObserved interface RX + TX, including protocol overhead.\nEvents can drop under load; this is an estimate.\nSampling runs only while this tab is visible.", rates[0], state_->interfaces[0] ? "" : " (unavailable)", rates[1], state_->interfaces[1] ? "" : " (unavailable)");
#else
        std::snprintf(text, sizeof(text), "Traffic reporting unavailable in this build.");
#endif
    } else {
        const auto draw = crystal_ui_metrics_snapshot();
        const uint64_t frames = draw.frames - state_->draw.frames;
        const bool valid = elapsed > 0 && draw.sequence == state_->draw.sequence;
        const uint64_t average = valid && frames ? (draw.total_ms - state_->draw.total_ms) / frames : 0;
        lv_chart_set_next_value(charts_[3], series_[3][0], valid && frames ? std::min<uint64_t>(average, 32766) : LV_CHART_POINT_NONE);
        unsigned peak = 50;
        for (unsigned p = 0; p < kPoints; ++p) if (series_[3][0]->y_points[p] != LV_CHART_POINT_NONE)
            peak = std::max(peak, unsigned(series_[3][0]->y_points[p]));
        lv_chart_set_range(charts_[3], LV_CHART_AXIS_PRIMARY_Y, 0, std::min(32766u, peak + peak / 5));
        if (valid && frames) std::snprintf(text, sizeof(text), "Average: %llu ms | Last: %lu ms\nRedraws in sample: %llu\nIncludes diagnostics drawing; no panel VSYNC measurement.",
            static_cast<unsigned long long>(average), static_cast<unsigned long>(draw.last_ms), static_cast<unsigned long long>(frames));
        else std::snprintf(text, sizeof(text), "Waiting for redraw samples. Idle intervals appear as gaps.\nThis measures LVGL redraw work, not panel FPS.");
        state_->draw = draw;
    }
    label_text(labels_[tab], text);
}
