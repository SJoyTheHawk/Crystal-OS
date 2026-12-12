#!/usr/bin/env python3
"""Host LVGL + ASan/UBSan verification of BubstalOpsApp Phase 4 UI, AI cursor, input, and lifecycle."""

from __future__ import annotations

import os
from pathlib import Path
import subprocess

from capture_readme import CONF, png_from_ppm
from test_developer_tools_page import function

ROOT = Path(__file__).resolve().parents[1]

STUB = r'''
#pragma once
#include "lvgl.h"
#include "crystal_resources.hpp"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

class CrystalState {
public:
    explicit CrystalState(const char *, bool = false) {}
    bool get(const char *key, void *value, size_t *length) const {
        auto it = kv_.find(key);
        if (it == kv_.end() || !length) return false;
        if (*length < it->second.size()) return false;
        std::memcpy(value, it->second.data(), it->second.size());
        *length = it->second.size();
        return true;
    }
    bool set(const char *key, const void *value, size_t length) {
        kv_[key] = std::string(static_cast<const char *>(value), length);
        return true;
    }
    bool erase(const char *key) { kv_.erase(key); return true; }
    bool get_u32(const char *key, uint32_t *value) const {
        auto it = u32_.find(key);
        if (it == u32_.end() || !value) return false;
        *value = it->second;
        return true;
    }
    bool set_u32(const char *key, uint32_t value) { u32_[key] = value; return true; }
private:
    std::map<std::string, std::string> kv_;
    std::map<std::string, uint32_t> u32_;
};

class CrystalApp {
public:
    CrystalApp(const char *, const void *) {}
    virtual ~CrystalApp() = default;
    virtual bool onCreate() { return true; }
    virtual bool onDestroy() { return true; }
    virtual bool onPause() { return true; }
    virtual bool onResume() { return true; }
    lv_area_t getVisualArea() { return {0, 40, 719, 719}; }
    CrystalState &state() { return state_; }
    const CrystalState &state() const { return state_; }
    CrystalResources resources_;
    bool trackObject(lv_obj_t *object);
    void setStartupBudget(unsigned) {}
private:
    CrystalState state_{"Bubstal Ops"};
};
'''

HARNESS = r'''
#define private public
#define protected public
#include "bubstal_ops_app.hpp"
#undef private
#undef protected
#include <cassert>
#include <cstdio>
#include <cstring>

static lv_color_t frame[720 * 720];

static void flush(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *pixels)
{
    for (int y = area->y1; y <= area->y2; ++y) {
        for (int x = area->x1; x <= area->x2; ++x) {
            if (x >= 0 && x < 720 && y >= 0 && y < 720) {
                frame[y * 720 + x] = *pixels;
            }
            ++pixels;
        }
    }
    lv_disp_flush_ready(driver);
}

static void tick_ms(uint32_t ms)
{
    const uint32_t steps = (ms + 15) / 16;
    for (uint32_t i = 0; i < steps; ++i) {
        lv_tick_inc(16);
        lv_timer_handler();
    }
}

static void capture_ppm(lv_disp_t *disp, const char *path)
{
    tick_ms(128);
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(disp);
    FILE *f = std::fopen(path, "wb");
    assert(f);
    std::fprintf(f, "P6\n720 720\n255\n");
    for (lv_color_t px : frame) {
        lv_color32_t c;
        c.full = lv_color_to32(px);
        const unsigned char b[3] = {c.ch.red, c.ch.green, c.ch.blue};
        assert(std::fwrite(b, 1, 3, f) == 3);
    }
    assert(std::fclose(f) == 0);
}

int main()
{
    lv_init();
    static lv_color_t draw_mem[720 * 64];
    static lv_disp_draw_buf_t draw_buf;
    lv_disp_draw_buf_init(&draw_buf, draw_mem, nullptr, 720 * 64);

    static lv_disp_drv_t drv;
    lv_disp_drv_init(&drv);
    drv.hor_res = 720;
    drv.ver_res = 720;
    drv.draw_buf = &draw_buf;
    drv.flush_cb = flush;
    lv_disp_t *disp = lv_disp_drv_register(&drv);

    lv_obj_set_style_bg_color(lv_scr_act(), lv_color_hex(0x0b0f14), 0);

    BubstalOpsApp app;
    assert(app.onCreate());
    assert(app.decoder_.initialized());
    assert(app.decode_count_ == 1);
    assert(std::strstr(lv_label_get_text(app.info_label_), "FULL 720x448 OK") != nullptr);
    capture_ppm(disp, "bubstal_main.ppm");

    // 1. Simulate Streaming telemetry + AI Cursor + DevTools error
    bubstal::BubstalTelemetry tele{};
    tele.net_state = bubstal::NetState::Streaming;
    std::snprintf(tele.route_name, sizeof(tele.route_name), "ETH");
    std::snprintf(tele.status_detail, sizeof(tele.status_detail), "Streaming");
    std::snprintf(tele.page_title, sizeof(tele.page_title), "OTP Verification - Bubstal");
    tele.fps_x10 = 148;
    tele.rx_kbps = 96;
    tele.full_frames = 1;
    tele.delta_frames = 12;
    tele.last_decode_us = 11200;
    tele.has_cursor = true;
    tele.cursor_remote_x = 640;
    tele.cursor_remote_y = 400;
    std::snprintf(tele.cursor_action, sizeof(tele.cursor_action), "click");
    std::snprintf(tele.cursor_label, sizeof(tele.cursor_label), "Verify Button");
    tele.cursor_seq = 1;
    tele.devtools_error_count = 2;
    std::snprintf(tele.last_devtools_msg, sizeof(tele.last_devtools_msg), "TypeError: otpInput is null");
    app.net_.hostSetTelemetry(tele);

    tick_ms(300);
    assert(app.cursor_visible_);
    assert(!lv_obj_has_flag(app.cursor_dot_, LV_OBJ_FLAG_HIDDEN));
    assert(!lv_obj_has_flag(app.cursor_pill_, LV_OBJ_FLAG_HIDDEN));
    assert(std::strcmp(lv_label_get_text(app.devtools_badge_lbl_), "! 2") == 0);
    assert(std::strstr(lv_label_get_text(app.hud_title_), "OTP Verification") != nullptr);

    // Move cursor -> 200ms ease-out animation runs
    tele.cursor_remote_x = 960;
    tele.cursor_remote_y = 260;
    tele.cursor_seq = 2;
    app.net_.hostSetTelemetry(tele);
    tick_ms(260);
    assert(app.cursor_visible_);
    capture_ppm(disp, "bubstal_cursor.ppm");

    // 4s idle auto-hide
    tick_ms(4100);
    assert(!app.cursor_visible_);
    assert(lv_obj_has_flag(app.cursor_dot_, LV_OBJ_FLAG_HIDDEN));

    // 2. DevTools modal inspect + clear badge
    lv_event_send(app.btn_devtools_, LV_EVENT_CLICKED, &app);
    assert(app.devtools_modal_ != nullptr);
    assert(std::strstr(lv_label_get_text(app.devtools_msg_lbl_), "TypeError: otpInput is null") != nullptr);
    app.closeDevtoolsModal();
    assert(app.devtools_modal_ == nullptr);

    // 3. Take Over + Touch drag throttling + Scroll + OTP numpad
    app.net_.hostClearSent();
    lv_event_send(app.btn_take_over_, LV_EVENT_CLICKED, &app);
    assert(app.take_over_local_);
    assert(app.net_.hostSentCount() == 1);
    assert(std::strstr(app.net_.hostSentAt(0), "\"type\":\"take_over\",\"active\":true") != nullptr);

    app.net_.hostClearSent();
    app.handleViewportTouch(LV_EVENT_PRESSED, 360, 224, 1000);
    app.handleViewportTouch(LV_EVENT_PRESSING, 370, 224, 1010); // throttled (<30ms)
    app.handleViewportTouch(LV_EVENT_PRESSING, 380, 224, 1035); // sent (>=30ms)
    app.handleViewportTouch(LV_EVENT_RELEASED, 380, 224, 1050);
    assert(app.net_.hostSentCount() == 3);
    assert(std::strstr(app.net_.hostSentAt(0), "\"mousePressed\"") != nullptr);
    assert(std::strstr(app.net_.hostSentAt(1), "\"mouseMoved\"") != nullptr);
    assert(std::strstr(app.net_.hostSentAt(2), "\"mouseReleased\"") != nullptr);

    app.net_.hostClearSent();
    lv_event_send(app.btn_scroll_dn_, LV_EVENT_CLICKED, &app);
    assert(app.net_.hostSentCount() == 1);
    assert(std::strstr(app.net_.hostSentAt(0), "\"mouseWheel\"") != nullptr);
    assert(std::strstr(app.net_.hostSentAt(0), "\"deltaY\":360") != nullptr);

    app.net_.hostClearSent();
    lv_event_send(app.numpad_btns_[4], LV_EVENT_CLICKED, &app); // '5'
    lv_event_send(app.numpad_btns_[11], LV_EVENT_CLICKED, &app); // Enter
    assert(app.net_.hostSentCount() == 4);
    assert(std::strstr(app.net_.hostSentAt(0), "\"key\":\"5\"") != nullptr);
    assert(std::strstr(app.net_.hostSentAt(2), "\"key\":\"Enter\"") != nullptr);

    // 4. Settings modal: loopback rejection warning + valid save & NVS persistence + Self-Test
    lv_event_send(app.btn_settings_, LV_EVENT_CLICKED, &app);
    assert(app.settings_modal_ != nullptr);
    capture_ppm(disp, "bubstal_settings.ppm");

    lv_textarea_set_text(app.ta_url_, "http://127.0.0.1:8787");
    lv_textarea_set_text(app.ta_jwt_, "test-jwt-token");
    app.applySettingsFromModal();
    assert(app.settings_modal_ != nullptr);
    assert(std::strstr(lv_label_get_text(app.settings_err_lbl_), "127.0.0.1") != nullptr);

    lv_textarea_set_text(app.ta_url_, "http://192.168.1.183:8787");
    lv_event_send(app.btn_proto_, LV_EVENT_CLICKED, &app);
    app.applySettingsFromModal();
    assert(app.settings_modal_ == nullptr);
    assert(std::strcmp(app.cfg_.server_url, "http://192.168.1.183:8787") == 0);
    bubstal::BubstalConfig reloaded{};
    bubstal::load_config(app.state(), &reloaded);
    assert(std::strcmp(reloaded.server_url, "http://192.168.1.183:8787") == 0);
    assert(!reloaded.use_delta_v1);

    // 5. Pause/Resume/Destroy + 5x create/destroy leak check
    assert(app.onPause());
    assert(!app.take_over_local_);
    assert(app.onResume());
    assert(app.onDestroy());
    assert(!app.decoder_.initialized());
    assert(app.resources_.report().clean());
    lv_obj_clean(lv_scr_act());

    for (int cycle = 0; cycle < 5; ++cycle) {
        assert(app.onCreate());
        tick_ms(64);
        assert(app.onDestroy());
        assert(!app.decoder_.initialized());
        assert(app.resources_.report().clean());
        lv_obj_clean(lv_scr_act());
    }

    std::puts("PASS: BubstalOpsApp Phase 4 UI, AI cursor, input mapping, Settings modal, and 5x clean teardown");
    return 0;
}
'''


def main() -> None:
    work = ROOT / ".cache/bubstal-phase4-host"
    work.mkdir(parents=True, exist_ok=True)
    track = function(
        (ROOT / "components/crystal_app/src/crystal_app.cpp").read_text(),
        "bool CrystalApp::trackObject(lv_obj_t *object)",
    )
    (work / "fixture.hpp").write_text(STUB + "\ninline " + track)
    (work / "crystal_app.hpp").write_text('#include "fixture.hpp"\n')
    (work / "lv_conf.h").write_text(CONF)
    (work / "check.cpp").write_text(HARNESS)

    (work / "CMakeLists.txt").write_text(
        f'''cmake_minimum_required(VERSION 3.16)
project(bubstal_phase4_host LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra)
add_link_options(-fsanitize=address,undefined)
set(LV_CONF_PATH "{work}/lv_conf.h" CACHE STRING "" FORCE)
add_subdirectory("{ROOT}/managed_components/lvgl__lvgl" lvgl)
add_executable(check
    "{work}/check.cpp"
    "{ROOT}/components/bubstal_ops_app/src/bubstal_proto.cpp"
    "{ROOT}/components/bubstal_ops_app/src/bubstal_decoder.cpp"
    "{ROOT}/components/bubstal_ops_app/src/bubstal_net.cpp"
    "{ROOT}/components/bubstal_ops_app/src/bubstal_ops_app.cpp"
    "{ROOT}/components/bubstal_ops_app/src/bubstal_icon.c"
    "{ROOT}/components/crystal_package/src/crystal_resources.cpp"
)
target_include_directories(check PRIVATE
    "{work}"
    "{ROOT}/components/bubstal_ops_app/include"
    "{ROOT}/components/crystal_package/include"
)
target_link_libraries(check PRIVATE lvgl)
'''
    )

    subprocess.run(["cmake", "-S", str(work), "-B", str(work / "build")], check=True)
    subprocess.run(["cmake", "--build", str(work / "build"), "-j", "8"], check=True)
    subprocess.run(
        [str(work / "build/check")],
        cwd=work,
        env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0", UBSAN_OPTIONS="halt_on_error=1"),
        check=True,
    )
    png_from_ppm(work / "bubstal_main.ppm", work / "bubstal_main.png")
    png_from_ppm(work / "bubstal_cursor.ppm", work / "bubstal_cursor.png")
    png_from_ppm(work / "bubstal_settings.ppm", work / "bubstal_settings.png")
    print(
        "Captured host screenshots:",
        work / "bubstal_main.png",
        work / "bubstal_cursor.png",
        work / "bubstal_settings.png",
    )


if __name__ == "__main__":
    main()
