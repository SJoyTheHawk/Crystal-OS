#!/usr/bin/env python3
"""Benchmark production Clock refreshes with real LVGL at 480px and 720px.

Time and timer services are fixtures. Counts measure host redraw work, not
device FPS, render latency, or power consumption.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile
from test_developer_tools_page import function
from test_manage_apps_page import CONF

ROOT = Path(__file__).resolve().parents[1]
FIXTURE = r'''
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include "lvgl.h"
static time_t now_seconds = 1805673600;
static bool use_24h = true;
static time_t fixture_time(time_t *) { return now_seconds; }
static bool crystal_time_format_24() { return use_24h; }
struct CrystalTimerState {
    bool running = false, paused = false;
    uint32_t remaining_seconds = 0;
};
static CrystalTimerState timer_state;
static CrystalTimerState crystal_timer_state() { return timer_state; }
class ClockApp {
public:
    lv_obj_t *clock_label_, *date_label_, *timer_label_, *timer_status_;
    lv_obj_t *timer_arc_, *stopwatch_label_, *stopwatch_status_;
    uint32_t selected_duration_ = 180, stopwatch_elapsed_ = 0, stopwatch_started_ = 0;
    bool stopwatch_running_ = false;
    void refresh();
    void refresh_timer();
    void refresh_stopwatch();
};
static unsigned redraws;
static uint64_t rendered_pixels;
static void flush(lv_disp_drv_t *driver, const lv_area_t *, lv_color_t *) {
    lv_disp_flush_ready(driver);
}
static void monitor(lv_disp_drv_t *, uint32_t, uint32_t pixels) {
    ++redraws; rendered_pixels += pixels;
}
'''
CHECK = r'''
int main(int argc, char **argv) {
    assert(argc == 2);
    const int side = std::atoi(argv[1]);
    setenv("TZ", "UTC0", 1); tzset();
    lv_init();
    static lv_color_t pixels[720 * 20];
    static lv_disp_draw_buf_t buffer;
    lv_disp_draw_buf_init(&buffer, pixels, nullptr, side * 20);
    static lv_disp_drv_t driver;
    lv_disp_drv_init(&driver);
    driver.hor_res = driver.ver_res = side;
    driver.draw_buf = &buffer; driver.flush_cb = flush; driver.monitor_cb = monitor;
    auto *display = lv_disp_drv_register(&driver);
    ClockApp app;
    lv_obj_t **labels[] = {&app.clock_label_, &app.date_label_, &app.timer_label_,
        &app.timer_status_, &app.stopwatch_label_, &app.stopwatch_status_};
    for (unsigned i = 0; i < 6; ++i) {
        *labels[i] = lv_label_create(lv_scr_act());
        lv_obj_set_pos(*labels[i], 20, 20 + 30 * i);
    }
    app.timer_arc_ = lv_arc_create(lv_scr_act());
    lv_obj_set_pos(app.timer_arc_, 240, 240);
    lv_arc_set_range(app.timer_arc_, 0, 100);
    auto refresh = [&]() { app.refresh(); lv_refr_now(display); };
    auto equals = [](lv_obj_t *label, const char *value) {
        assert(std::strcmp(lv_label_get_text(label), value) == 0);
    };
    refresh(); lv_refr_now(display);
    redraws = 0; rendered_pixels = 0;
    for (int tick = 0; tick < 50; ++tick) { lv_tick_inc(200); refresh(); }
    const auto idle_redraws = redraws;
    const auto idle_pixels = rendered_pixels;
#if !BASELINE
    assert(idle_redraws == 0);
#endif
    redraws = 0; rendered_pixels = 0;
    for (int tick = 0; tick < 50; ++tick) {
        lv_tick_inc(200);
        if (tick % 5 == 0) ++now_seconds;
        refresh();
    }
#if !BASELINE
    assert(redraws == 10);
#endif
    std::printf("%dpx: fixed-time redraws=%u pixels=%llu; ticking redraws=%u pixels=%llu (50 polls each)\n",
        side, idle_redraws, static_cast<unsigned long long>(idle_pixels),
        redraws, static_cast<unsigned long long>(rendered_pixels));
    equals(app.timer_label_, "03:00"); equals(app.timer_status_, "Ready");
    assert(lv_arc_get_value(app.timer_arc_) == 100);
    timer_state = {true, false, 120}; refresh();
    equals(app.timer_label_, "02:00"); equals(app.timer_status_, "Running");
    assert(lv_arc_get_value(app.timer_arc_) == 66);
    timer_state = {false, true, 120}; refresh(); equals(app.timer_status_, "Paused");
    timer_state = {}; app.selected_duration_ = 30; refresh();
    equals(app.timer_label_, "00:30"); equals(app.timer_status_, "Ready");
    app.stopwatch_running_ = true; app.stopwatch_started_ = now_seconds - 65; refresh();
    equals(app.stopwatch_label_, "01:05"); equals(app.stopwatch_status_, "Running");
    app.stopwatch_running_ = false; app.stopwatch_elapsed_ = 65; refresh();
    equals(app.stopwatch_label_, "01:05"); equals(app.stopwatch_status_, "Stopped");
    app.stopwatch_elapsed_ = 0; refresh(); equals(app.stopwatch_label_, "00:00");
    use_24h = false; refresh();
    assert(std::strstr(lv_label_get_text(app.clock_label_), "AM") ||
           std::strstr(lv_label_get_text(app.clock_label_), "PM"));
    now_seconds = 1805759999; use_24h = true; refresh();
    equals(app.clock_label_, "23:59:59");
    const auto previous_day = std::string(lv_label_get_text(app.date_label_));
    ++now_seconds; refresh(); equals(app.clock_label_, "00:00:00");
    assert(previous_day != lv_label_get_text(app.date_label_));
    now_seconds -= 3600; refresh(); equals(app.clock_label_, "23:00:00");
    lv_obj_del(app.clock_label_); app.clock_label_ = lv_label_create(lv_scr_act());
    refresh(); equals(app.clock_label_, "23:00:00");
    lv_disp_remove(display);
    puts("PASS: unchanged values, second/date rollover, format/time correction, timer/stopwatch states, label recreation");
}
'''

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--baseline-ref', help='Measure source at a Git ref; skip optimization assertions')
    args = parser.parse_args()
    path = 'components/clock_app/src/clock_app.cpp'
    source = (subprocess.check_output(['git', 'show', f'{args.baseline_ref}:{path}'], cwd=ROOT, text=True)
              if args.baseline_ref else (ROOT / path).read_text())
    signatures = ['void format_seconds(uint32_t seconds, char *out, size_t out_size)',
                  'void ClockApp::refresh()', 'void ClockApp::refresh_timer()',
                  'void ClockApp::refresh_stopwatch()']
    if 'void set_label_text_if_changed(' in source:
        signatures.insert(0, 'void set_label_text_if_changed(lv_obj_t *label, const char *text)')
    production = chr(10).join(function(source, signature) for signature in signatures)
    with tempfile.TemporaryDirectory(prefix='crystal-clock-redraw-') as directory:
        work = Path(directory)
        (work / 'lv_conf.h').write_text(CONF)
        (work / 'check.cpp').write_text(chr(10).join([FIXTURE, '#define time fixture_time',
                                                   production, '#undef time', CHECK]))
        (work / 'CMakeLists.txt').write_text(f'''cmake_minimum_required(VERSION 3.16)
project(clock_redraw LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(LV_CONF_PATH "{work}/lv_conf.h" CACHE STRING "" FORCE)
add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
add_link_options(-fsanitize=address,undefined)
add_subdirectory("{ROOT}/managed_components/lvgl__lvgl" lvgl)
add_executable(check check.cpp)
target_compile_definitions(check PRIVATE BASELINE={int(bool(args.baseline_ref))})
target_compile_options(check PRIVATE -Wall -Wextra -Werror)
target_link_libraries(check PRIVATE lvgl)
''')
        subprocess.run(['cmake', '-S', str(work), '-B', str(work / 'build')], check=True, stdout=subprocess.DEVNULL)
        subprocess.run(['cmake', '--build', str(work / 'build'), '-j', '8'], check=True, stdout=subprocess.DEVNULL)
        for side in (480, 720):
            subprocess.run([str(work / 'build/check'), str(side)], check=True)

if __name__ == '__main__':
    main()
