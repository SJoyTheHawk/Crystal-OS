#!/usr/bin/env python3
"""Exercise production diagnostics with real LVGL and deterministic counters."""
from pathlib import Path
import os
import subprocess
from capture_readme import CONF, png_from_ppm
from test_developer_tools_page import function
ROOT = Path(__file__).resolve().parents[1]
STUB = r'''
#pragma once
#include <cassert>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include "lvgl.h"
#include "crystal_resources.hpp"
#define CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS 1
#define CONFIG_ESP_NETIF_REPORT_DATA_TRAFFIC 1
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_SPIRAM 2
#define MALLOC_CAP_8BIT 4
#define portNUM_PROCESSORS 2
using portMUX_TYPE = int;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
using UBaseType_t = unsigned;
using configRUN_TIME_COUNTER_TYPE = uint64_t;
using TaskHandle_t = void *;
struct TaskStatus_t { TaskHandle_t xHandle; UBaseType_t xTaskNumber; uint64_t ulRunTimeCounter; const char *pcTaskName; };
class CrystalApp {
public:
    CrystalApp(const char *name, const void *) : name_(name) {}
    virtual ~CrystalApp()=default;
    bool create(){return onCreate();} bool destroy(){return onDestroy();}
    bool pause(){return onPause();} bool resume(){return onResume();}
    const char *name()const{return name_;}
    CrystalResources resources_;
    bool trackObject(lv_obj_t *object);
    lv_area_t getVisualArea(){return {0,0,719,639};}
protected:
    virtual bool onCreate(){return true;} virtual bool onDestroy(){return true;}
    virtual bool onPause(){return true;} virtual bool onResume(){return true;}
private: const char *name_;
};
inline void crystal_keyboard_hide(){}
inline bool crystal_keyboard_show(lv_obj_t *,lv_obj_t *){return true;}
inline uint64_t test_us = 1000000;
inline bool overflow_tasks = false;
inline int64_t esp_timer_get_time() { return test_us; }
inline unsigned uxTaskGetSystemState(TaskStatus_t *tasks, unsigned capacity, uint64_t *total) {
    assert(capacity == 96); if (overflow_tasks) return 0;
    *total = test_us;
    tasks[0] = {reinterpret_cast<void *>(1), 1, test_us, "IDLE0"};
    tasks[1] = {reinterpret_cast<void *>(2), 2, test_us / 2, "lvgl"};
    return 2;
}
inline void *heap_caps_malloc(size_t n, unsigned) {return std::malloc(n);}
inline void heap_caps_free(void *p) {std::free(p);}
inline size_t heap_caps_get_free_size(unsigned caps) { return caps & 1 ? 200 * 1024 : 24 * 1024 * 1024; }
inline size_t heap_caps_get_total_size(unsigned caps) { return caps & 1 ? 400 * 1024 : 32 * 1024 * 1024; }
inline size_t heap_caps_get_largest_free_block(unsigned) { return 128 * 1024; }
struct esp_netif_t { bool enabled = false; };
inline esp_netif_t wifi, ethernet;
using esp_event_base_t = const char *;
using esp_event_handler_instance_t = void *;
inline constexpr const char *IP_EVENT = "IP";
inline constexpr int IP_EVENT_TX_RX = 10, ESP_OK = 0;
struct ip_event_tx_rx_t { esp_netif_t *esp_netif; size_t len; int dir; };
inline void (*handler)(void *, esp_event_base_t, int32_t, void *) = nullptr;
inline int esp_event_handler_instance_register(esp_event_base_t, int, decltype(handler) cb, void *, void **out) { handler = cb; *out = reinterpret_cast<void *>(1); return 0; }
inline int esp_event_handler_instance_unregister(esp_event_base_t, int, void *) { handler = nullptr; return 0; }
inline esp_netif_t *esp_netif_get_handle_from_ifkey(const char *key) { return !std::strcmp(key, "WIFI_STA_DEF") ? &wifi : &ethernet; }
inline int esp_netif_tx_rx_event_enable(esp_netif_t *netif) { netif->enabled = true; return 0; }
inline int esp_netif_tx_rx_event_disable(esp_netif_t *netif) { netif->enabled = false; return 0; }
'''
HARNESS = r'''
#include "fixture.hpp"
#include "dev_diagnostics.hpp"
#include "dev_tester_app.hpp"
#include "crystal_ui_metrics.hpp"
#include <cstdio>
static CrystalDrawMetrics draw{0, 0, 0, 1};
CrystalDrawMetrics crystal_ui_metrics_snapshot() { return draw; }
static lv_color_t frame[720*720];
static void flush(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *pixels) {
    for (int y=area->y1;y<=area->y2;++y) for(int x=area->x1;x<=area->x2;++x) {
        if(x>=0&&x<720&&y>=0&&y<720) frame[y*720+x]=*pixels; ++pixels;
    }
    lv_disp_flush_ready(driver);
}
static lv_obj_t *find(lv_obj_t *root, const lv_obj_class_t *type) {
    if(lv_obj_check_type(root,type))return root;
    for(unsigned i=0;i<lv_obj_get_child_cnt(root);++i) if(auto *p=find(lv_obj_get_child(root,i),type))return p;
    return nullptr;
}
static bool text_has(lv_obj_t *root, const char *text) {
    if(lv_obj_check_type(root,&lv_label_class)&&std::strstr(lv_label_get_text(root),text))return true;
    for(unsigned i=0;i<lv_obj_get_child_cnt(root);++i)if(text_has(lv_obj_get_child(root,i),text))return true;
    return false;
}
static lv_point_t touch_point{};
static bool touching = false;
static void touch(lv_indev_drv_t *, lv_indev_data_t *data) { data->point=touch_point; data->state=touching?LV_INDEV_STATE_PRESSED:LV_INDEV_STATE_RELEASED; }
static void step() { test_us += 1000000; lv_tick_inc(1000); lv_timer_handler(); }
static void tab(lv_obj_t *tabs, unsigned index) { lv_tabview_set_act(tabs,index,LV_ANIM_OFF); lv_event_send(tabs,LV_EVENT_VALUE_CHANGED,nullptr); }
int main() {
    lv_init(); static lv_color_t pixels[720*40]; static lv_disp_draw_buf_t buffer;
    lv_disp_draw_buf_init(&buffer,pixels,nullptr,720*40);
    static lv_disp_drv_t driver;lv_disp_drv_init(&driver);driver.hor_res=driver.ver_res=720;driver.draw_buf=&buffer;driver.flush_cb=flush;
    auto *display=lv_disp_drv_register(&driver);
    static lv_indev_drv_t input;lv_indev_drv_init(&input);input.type=LV_INDEV_TYPE_POINTER;input.read_cb=touch;
    lv_indev_drv_register(&input);
    const auto timers = lv_timer_get_next(nullptr);
    {
        DevTesterApp resources;assert(!std::strcmp(resources.name(),"Resources"));
        assert(resources.create());step();
        auto *outer=find(lv_scr_act(),&lv_tabview_class);assert(outer);
        assert(!lv_obj_has_flag(lv_tabview_get_content(outer),LV_OBJ_FLAG_SCROLLABLE));
        touching=true;touch_point={690,180};step();
        for(int x=660;x>=60;x-=30){touch_point.x=x;step();}
        touching=false;step();assert(lv_tabview_get_tab_act(outer)==0);
        auto *buttons=lv_tabview_get_tab_btns(outer);lv_btnmatrix_set_selected_btn(buttons,1);
        lv_event_send(buttons,LV_EVENT_VALUE_CHANGED,nullptr);step();assert(lv_tabview_get_tab_act(outer)==1);
        assert(resources.pause());assert(resources.resume());assert(resources.destroy());assert(resources.resources_.report().clean());lv_obj_clean(lv_scr_act());step();
    }
    for(unsigned cycle=0;cycle<5;++cycle) {
        auto *page=lv_obj_create(lv_scr_act());lv_obj_set_size(page,720,640);lv_obj_set_style_pad_all(page,0,0);
        {
            DevDiagnostics diag(page);assert(diag.ready());auto *tabs=find(page,&lv_tabview_class);assert(tabs);
            assert(!lv_obj_has_flag(lv_tabview_get_content(tabs),LV_OBJ_FLAG_SCROLLABLE));
            diag.set_active(true);step();lv_obj_update_layout(page);
            const int original_x=lv_obj_get_scroll_x(lv_tabview_get_content(tabs));
            touching=true;touch_point={690,220};step();
            for(int x=660;x>=60;x-=30){touch_point.x=x;step();}
            touching=false;step();
            assert(lv_tabview_get_tab_act(tabs)==0);
            assert(lv_obj_get_scroll_x(lv_tabview_get_content(tabs))==original_x);
            auto *buttons=lv_tabview_get_tab_btns(tabs);lv_btnmatrix_set_selected_btn(buttons,1);
            lv_event_send(buttons,LV_EVENT_VALUE_CHANGED,nullptr);step();
            assert(lv_tabview_get_tab_act(tabs)==1);
            tab(tabs,0);step();
            assert(text_has(page,"Internal: 200 / 400 KiB"));
            auto *chart=find(lv_obj_get_child(lv_tabview_get_content(tabs),0),&lv_chart_class);
            assert(chart&&lv_chart_get_point_count(chart)==60);
            tab(tabs,1);step();assert(text_has(page,"Task 1"));assert(text_has(page,"50%"));
            overflow_tasks=true;step();assert(text_has(page,"snapshot unavailable"));overflow_tasks=false;
            tab(tabs,2);assert(wifi.enabled&&ethernet.enabled&&handler);
            ip_event_tx_rx_t packet{&wifi,2048,0};handler(nullptr,IP_EVENT,IP_EVENT_TX_RX,&packet);
            packet={&ethernet,4096,1};handler(nullptr,IP_EVENT,IP_EVENT_TX_RX,&packet);step();
            assert(text_has(page,"Wi-Fi: 2 KiB/s")&&text_has(page,"Ethernet: 4 KiB/s"));
            diag.set_active(false);assert(!wifi.enabled&&!ethernet.enabled&&!handler);
            diag.set_active(true);assert(wifi.enabled);tab(tabs,3);assert(!wifi.enabled&&!handler);
            draw.frames+=4;draw.total_ms+=40;draw.last_ms=12;step();
            assert(text_has(page,"Average: 10 ms"));
            step();assert(text_has(page,"Waiting for redraw samples"));
            tab(tabs,0);step();lv_obj_update_layout(page);lv_refr_now(display);
            if(cycle==0) {FILE *out=std::fopen("diagnostics.ppm","wb");assert(out);std::fprintf(out,"P6\n720 720\n255\n");
                for(auto pixel:frame){lv_color32_t rgb;rgb.full=lv_color_to32(pixel);const unsigned char data[]={rgb.ch.red,rgb.ch.green,rgb.ch.blue};std::fwrite(data,1,3,out);}std::fclose(out);}
        }
        assert(!wifi.enabled&&!ethernet.enabled&&!handler);lv_obj_del(page);step();
        assert(lv_timer_get_next(nullptr)==timers);
    }
    std::puts("PASS: diagnostic counters, tab ownership, pause/reopen, graphs and teardown");
}
'''
def main():
    work=ROOT/'.cache/p45-diagnostics'; work.mkdir(parents=True,exist_ok=True)
    (work/'freertos').mkdir(exist_ok=True)
    (work/'lv_conf.h').write_text(CONF)
    track = function((ROOT/'components/crystal_app/src/crystal_app.cpp').read_text(), 'bool CrystalApp::trackObject(lv_obj_t *object)')
    (work/'fixture.hpp').write_text(STUB + chr(10) + 'inline ' + track)
    (work/'crystal_ui_metrics.hpp').write_text((ROOT/'components/crystal_shell/include/crystal_ui_metrics.hpp').read_text())
    for name in ('esp_heap_caps.h','esp_timer.h','esp_event.h','esp_netif.h','crystal_app.hpp','crystal_shell.hpp','freertos/FreeRTOS.h','freertos/task.h'):
        (work/name).write_text('#include "fixture.hpp"\n')
    (work/'check.cpp').write_text(HARNESS)
    (work/'CMakeLists.txt').write_text(f'''cmake_minimum_required(VERSION 3.16)
project(diagnostics LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
add_link_options(-fsanitize=address,undefined)
set(LV_CONF_PATH "{work}/lv_conf.h" CACHE STRING "" FORCE)
add_subdirectory("{ROOT}/managed_components/lvgl__lvgl" lvgl)
add_executable(check "{work}/check.cpp" "{ROOT}/components/dev_tester/src/dev_diagnostics.cpp" "{ROOT}/components/dev_tester/src/dev_tester_app.cpp" "{ROOT}/components/dev_tester/src/dev_tester_icon.c")
target_include_directories(check PRIVATE "{work}" "{ROOT}/components/dev_tester/include")
target_compile_definitions(check PRIVATE CONFIG_IDF_TARGET_ESP32P4=1)
target_sources(check PRIVATE "{ROOT}/components/crystal_package/src/crystal_resources.cpp")
target_include_directories(check PRIVATE "{ROOT}/components/crystal_package/include")
target_link_libraries(check PRIVATE lvgl)
''')
    subprocess.run(['cmake','-S',str(work),'-B',str(work/'build')],check=True)
    subprocess.run(['cmake','--build',str(work/'build'),'-j','8'],check=True)
    subprocess.run([str(work/'build/check')],cwd=work,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0',UBSAN_OPTIONS='halt_on_error=1'),check=True)
    png_from_ppm(work/'diagnostics.ppm',work/'diagnostics.png')
if __name__=='__main__':main()
