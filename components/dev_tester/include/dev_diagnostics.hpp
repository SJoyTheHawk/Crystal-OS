/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once
#include "lvgl.h"

// All methods run on the LVGL thread; the event callback only updates counters.
class DevDiagnostics {
public:
    explicit DevDiagnostics(lv_obj_t *parent);
    ~DevDiagnostics();
    bool ready() const { return root_ != nullptr; }
    void set_active(bool active);
private:
    void sample();
    void stop_network();
    static void tick(lv_timer_t *timer);
    static void changed(lv_event_t *event);
    lv_obj_t *root_ = nullptr, *tabs_ = nullptr;
    lv_obj_t *charts_[4]{}, *labels_[4]{};
    lv_chart_series_t *series_[4][2]{};
    lv_timer_t *timer_ = nullptr;
    struct State;
    State *state_ = nullptr;
};
