#!/usr/bin/env python3
"""Exercise production Video app with LVGL, real AVI parser, and mock JPEG/RTOS."""
from pathlib import Path
import os
import subprocess
from capture_readme import CONF, png_from_ppm
from test_developer_tools_page import function
ROOT=Path(__file__).resolve().parents[1]
STUB=r'''
#pragma once
#include "lvgl.h"
#include "crystal_resources.hpp"
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>
#include <atomic>
class CrystalApp {
public:
    CrystalApp(const char *, const void *) {}
    virtual ~CrystalApp() = default;
    virtual bool onCreate(){return true;} virtual bool onDestroy(){return true;}
    virtual bool onPause(){return true;} virtual bool onResume(){return true;}
    lv_area_t getVisualArea(){return {0,0,719,639};}
    CrystalResources resources_;
    bool trackObject(lv_obj_t *object);
    void setStartupBudget(unsigned){}
};
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define pdPASS 1
#define pdMS_TO_TICKS(ms) (ms)
inline bool fail_task=false;
inline std::vector<std::thread> workers;
inline int xTaskCreateWithCaps(void (*fn)(void *), const char *, unsigned, void *arg, unsigned, void *, unsigned) {
    if(fail_task)return 0; workers.emplace_back([fn,arg]{fn(arg);});return pdPASS;
}
inline void vTaskDelay(unsigned ms){std::this_thread::sleep_for(std::chrono::milliseconds(ms));}
inline void vTaskDeleteWithCaps(void *){}
inline int64_t esp_timer_get_time(){return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
inline void *heap_caps_malloc(size_t bytes,unsigned){return std::malloc(bytes);}
inline void *heap_caps_aligned_alloc(size_t alignment,size_t bytes,unsigned){void *p=nullptr;return posix_memalign(&p,alignment,bytes)?nullptr:p;}
inline void heap_caps_free(void *p){std::free(p);}
using jpeg_dec_handle_t=void *;
struct jpeg_dec_config_t {int output_type;};
#define DEFAULT_JPEG_DEC_CONFIG() {0}
#define JPEG_PIXEL_FORMAT_RGB565_LE 0
#define JPEG_PIXEL_FORMAT_RGB565_BE 1
#define JPEG_ERR_OK 0
struct jpeg_dec_io_t {uint8_t *inbuf;int inbuf_len;uint8_t *outbuf;};
struct jpeg_dec_header_info_t {unsigned width,height;};
inline std::atomic<bool> fail_decode{false};
inline int jpeg_dec_open(jpeg_dec_config_t *,void **decoder){*decoder=reinterpret_cast<void *>(1);return 0;}
inline int jpeg_dec_close(void *){return 0;}
inline int jpeg_dec_parse_header(void *,jpeg_dec_io_t *io,jpeg_dec_header_info_t *info){assert(io->inbuf_len>2&&io->inbuf[0]==255&&io->inbuf[1]==216);info->width=320;info->height=240;return 0;}
inline int jpeg_dec_get_outbuf_len(void *,int *n){*n=320*240*2;return 0;}
inline int jpeg_dec_process(void *,jpeg_dec_io_t *io){if(fail_decode)return -1;auto *p=reinterpret_cast<lv_color_t *>(io->outbuf);for(unsigned y=0;y<240;++y)for(unsigned x=0;x<320;++x)p[y*320+x]=lv_color_hex((x<160?0x087bdb:0x22a67a)+(y/8));return 0;}
'''
HARNESS=r'''
#include "fixture.hpp"
#include "video_app.hpp"
#include <cstdio>
static lv_color_t frame[720*720];
static void flush(lv_disp_drv_t *driver,const lv_area_t *area,lv_color_t *pixels){for(int y=area->y1;y<=area->y2;++y)for(int x=area->x1;x<=area->x2;++x){if(x>=0&&x<720&&y>=0&&y<720)frame[y*720+x]=*pixels;++pixels;}lv_disp_flush_ready(driver);}
static lv_obj_t *find(lv_obj_t *root,const lv_obj_class_t *type){if(lv_obj_check_type(root,type))return root;for(unsigned i=0;i<lv_obj_get_child_cnt(root);++i)if(auto *p=find(lv_obj_get_child(root,i),type))return p;return nullptr;}
static bool has(lv_obj_t *root,const char *s){if(lv_obj_check_type(root,&lv_label_class)&&std::strstr(lv_label_get_text(root),s))return true;for(unsigned i=0;i<lv_obj_get_child_cnt(root);++i)if(has(lv_obj_get_child(root,i),s))return true;return false;}
static void step(unsigned n=1){for(unsigned i=0;i<n;++i){lv_tick_inc(33);lv_timer_handler();std::this_thread::sleep_for(std::chrono::milliseconds(10));}}
static void wait_text(const char *text){for(unsigned i=0;i<300&&!has(lv_scr_act(),text);++i)step();assert(has(lv_scr_act(),text));}
static void join(){for(auto &worker:workers)if(worker.joinable())worker.join();workers.clear();}
int main(){lv_init();static lv_color_t pixels[720*40];static lv_disp_draw_buf_t buffer;lv_disp_draw_buf_init(&buffer,pixels,nullptr,720*40);static lv_disp_drv_t driver;lv_disp_drv_init(&driver);driver.hor_res=driver.ver_res=720;driver.draw_buf=&buffer;driver.flush_cb=flush;auto *display=lv_disp_drv_register(&driver);
    VideoApp app;assert(app.onCreate());wait_text("1 / 20 frames");
    auto *button=find(lv_scr_act(),&lv_btn_class);auto *slider=find(lv_scr_act(),&lv_slider_class);auto *image=find(lv_scr_act(),&lv_img_class);assert(button&&slider&&image&&!lv_obj_has_flag(image,LV_OBJ_FLAG_HIDDEN));
    lv_event_send(button,LV_EVENT_CLICKED,nullptr);wait_text("3 / 20 frames");
    assert(app.onPause());step(15);assert(app.onResume());step();
    assert(has(button,"Play"));lv_slider_set_value(slider,1000,LV_ANIM_OFF);lv_event_send(slider,LV_EVENT_RELEASED,nullptr);wait_text("20 / 20 frames");
    lv_refr_now(display);FILE *out=std::fopen("video.ppm","wb");assert(out);std::fprintf(out,"P6\n720 720\n255\n");for(auto p:frame){lv_color32_t rgb;rgb.full=lv_color_to32(p);const unsigned char data[]={rgb.ch.red,rgb.ch.green,rgb.ch.blue};std::fwrite(data,1,3,out);}std::fclose(out);
    lv_event_send(button,LV_EVENT_CLICKED,nullptr);wait_text("1 / 20 frames");
    // Close while the worker is active; it must not access deleted LVGL objects.
    assert(app.onDestroy());assert(app.resources_.report().clean());lv_obj_clean(lv_scr_act());join();
    for(unsigned i=0;i<5;++i){assert(app.onCreate());step();assert(app.onDestroy());assert(app.resources_.report().clean());lv_obj_clean(lv_scr_act());}
    join();step();
    fail_task=true;assert(app.onCreate());wait_text("Could not start video worker");app.onDestroy();assert(app.resources_.report().clean());lv_obj_clean(lv_scr_act());fail_task=false;
    fail_decode=true;assert(app.onCreate());wait_text("JPEG decoding failed");app.onDestroy();assert(app.resources_.report().clean());lv_obj_clean(lv_scr_act());join();
    std::puts("PASS: video preview/play/pause/seek/replay, worker failures and close/reopen lifetime");
}
'''
def main():
    work=ROOT/'.cache/p45-video';work.mkdir(parents=True,exist_ok=True);(work/'freertos').mkdir(exist_ok=True)
    track = function((ROOT/'components/crystal_app/src/crystal_app.cpp').read_text(), 'bool CrystalApp::trackObject(lv_obj_t *object)')
    (work/'fixture.hpp').write_text(STUB + chr(10) + 'inline ' + track);(work/'lv_conf.h').write_text(CONF);(work/'check.cpp').write_text(HARNESS)
    for name in ('crystal_app.hpp','esp_jpeg_dec.h','esp_heap_caps.h','esp_timer.h','freertos/FreeRTOS.h','freertos/task.h'):(work/name).write_text('#include "fixture.hpp"\n')
    data=(ROOT/'components/video_app/assets/demo.avi').read_bytes()
    # Production source uses linker blob symbols; supply equivalent test pointers.
    source=(ROOT/'components/video_app/src/video_app.cpp').read_text()
    source=source.replace('extern const uint8_t video_demo_start[] asm("_binary_crystal_video_demo_start");','extern const uint8_t video_demo_start[];').replace('extern const uint8_t video_demo_end[] asm("_binary_crystal_video_demo_end");',f'static const uint8_t *video_demo_end = video_demo_start + {len(data)};')
    (work/'video.cpp').write_text(source)
    (work/'demo.cpp').write_text('extern const unsigned char video_demo_start[] = {'+','.join(map(str,data))+'};\n')
    (work/'CMakeLists.txt').write_text(f'''cmake_minimum_required(VERSION 3.16)
project(video_test LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
add_link_options(-fsanitize=address,undefined)
set(LV_CONF_PATH "{work}/lv_conf.h" CACHE STRING "" FORCE)
add_subdirectory("{ROOT}/managed_components/lvgl__lvgl" lvgl)
add_executable(check "{work}/check.cpp" "{work}/video.cpp" "{work}/demo.cpp" "{ROOT}/components/video_app/src/crystal_avi.cpp" "{ROOT}/components/video_app/src/video_icon.c")
target_include_directories(check PRIVATE "{work}" "{ROOT}/components/video_app/include")
target_sources(check PRIVATE "{ROOT}/components/crystal_package/src/crystal_resources.cpp")
target_include_directories(check PRIVATE "{ROOT}/components/crystal_package/include")
target_link_libraries(check PRIVATE lvgl)
''')
    subprocess.run(['cmake','-S',str(work),'-B',str(work/'build')],check=True)
    subprocess.run(['cmake','--build',str(work/'build'),'-j','8'],check=True)
    subprocess.run([str(work/'build/check')],cwd=work,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0',UBSAN_OPTIONS='halt_on_error=1'),check=True)
    png_from_ppm(work/'video.ppm',work/'video.png')
if __name__=='__main__':main()
