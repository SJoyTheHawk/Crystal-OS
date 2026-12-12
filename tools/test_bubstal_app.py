#!/usr/bin/env python3
"""Host LVGL + ASan/UBSan verification of BubstalOpsApp Phase 2 UI and lifecycle."""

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

static void capture_ppm(lv_disp_t *disp, const char *path)
{
    for (int i = 0; i < 8; ++i) {
        lv_tick_inc(16);
        lv_timer_handler();
    }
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
    capture_ppm(disp, "bubstal_full.ppm");

    lv_event_send(app.btn_delta_, LV_EVENT_CLICKED, &app);
    assert(app.decode_count_ == 2);
    assert(app.delta_applied_);
    assert(std::strstr(lv_label_get_text(app.info_label_), "DELTA 128x128 OK") != nullptr);
    capture_ppm(disp, "bubstal_delta.ppm");

    const bool initial_proto = app.cfg_.use_delta_v1;
    lv_event_send(app.btn_proto_, LV_EVENT_CLICKED, &app);
    assert(app.cfg_.use_delta_v1 == !initial_proto);
    bubstal::BubstalConfig reloaded{};
    bubstal::load_config(app.state(), &reloaded);
    assert(reloaded.use_delta_v1 == !initial_proto);
    lv_event_send(app.btn_proto_, LV_EVENT_CLICKED, &app);
    assert(app.cfg_.use_delta_v1 == initial_proto);

    assert(app.onPause());
    assert(app.onResume());
    assert(app.onDestroy());
    assert(!app.decoder_.initialized());
    assert(app.resources_.report().clean());
    lv_obj_clean(lv_scr_act());

    for (int cycle = 0; cycle < 5; ++cycle) {
        assert(app.onCreate());
        for (int i = 0; i < 4; ++i) {
            lv_tick_inc(16);
            lv_timer_handler();
        }
        assert(app.onDestroy());
        assert(!app.decoder_.initialized());
        assert(app.resources_.report().clean());
        lv_obj_clean(lv_scr_act());
    }

    std::puts("PASS: BubstalOpsApp Phase 2 LVGL layout, delta patch blit, and 5x clean teardown");
    return 0;
}
'''


def main() -> None:
    work = ROOT / ".cache/bubstal-phase2-host"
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
project(bubstal_phase2_host LANGUAGES C CXX)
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
    png_from_ppm(work / "bubstal_full.ppm", work / "bubstal_full.png")
    png_from_ppm(work / "bubstal_delta.ppm", work / "bubstal_delta.png")
    print(f"Captured host screenshots: {work / 'bubstal_full.png'} , {work / 'bubstal_delta.png'}")


if __name__ == "__main__":
    main()
