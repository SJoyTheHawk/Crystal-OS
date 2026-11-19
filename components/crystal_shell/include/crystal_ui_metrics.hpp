/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once
#include "lvgl.h"

// Install with the display lock held. Reports redraw work, not panel VSYNC FPS.
// Also restores the saved CPU/FPS overlay visibility on this display.
void crystal_ui_metrics_start(lv_disp_t *display);

// Read with the LVGL lock held. Cumulative redraw work, not panel refresh rate.
struct CrystalDrawMetrics {
    uint64_t frames = 0;
    uint64_t total_ms = 0;
    uint32_t last_ms = 0;
    uint32_t sequence = 0;
};
CrystalDrawMetrics crystal_ui_metrics_snapshot();

bool crystal_resources_monitor_enabled();
// Call with the display lock held. Applies immediately and saves the preference.
void crystal_resources_monitor_set_enabled(bool enabled);
