#!/usr/bin/env python3
"""Production button recognizer, bounded stream and CrystalApp lifecycle regression."""
from pathlib import Path
import subprocess
import tempfile
from test_crystal_state import BROOKESIA, LOG, NVS, CHECK
from test_backend_idle import function
ROOT = Path(__file__).resolve().parents[1]
LVGL = """#pragma once
#include <cstdint>
inline uint32_t lv_tick_get() { return 0; }
inline uint32_t lv_tick_elaps(uint32_t) { return 0; }
struct lv_event_t {};
constexpr int LV_EVENT_DELETE = 0;
inline void *lv_event_get_user_data(lv_event_t *) { return nullptr; }
inline lv_obj_t *lv_event_get_target(lv_event_t *) { return nullptr; }
inline void lv_obj_add_event_cb(lv_obj_t *, void (*)(lv_event_t *), int, void *) {}
"""
TEST = r'''
#include "crystal_button_stream.hpp"
#include "crystal_restart_hold.hpp"
#include <memory>
using Type = CrystalButtonEventType;
static std::unique_ptr<CrystalButtonStream> stream;
static uint32_t epoch, now;
static bool available = true;
static void sample(bool level, uint32_t at, bool restart = false) {
    now = at; stream->sample(level, at, epoch, restart);
}
static void arm(uint32_t at) { sample(true, at); sample(true, at + 30); }
static void press(uint32_t at) { sample(false, at); sample(false, at + 30); }
static void release(uint32_t at) { sample(true, at); sample(true, at + 30); }
static void backend() {
    stream.reset(new CrystalButtonStream);
    crystal_app_set_button_backend({
        [](CrystalButtonId) { return available; },
        [](CrystalButtonId, CrystalButtonState *out) { *out=stream->state(); return true; },
        [](CrystalButtonEvent *out) { return stream->poll(out); },
        [](uint32_t value) { epoch=value; }, [] {return now;}});
}
class ButtonApp : public CrystalApp {
public:
    ButtonApp() : CrystalApp("Button test") {}
    std::vector<CrystalButtonEvent> events;
    bool create_ok = true, close_on_press = false;
    uint32_t listener = 0;
    bool onCreate() override {
        listener=buttons().on(CrystalButtonId::Gpio2,kCrystalButtonAllEvents,[](const CrystalButtonEvent &e,void *ctx) {
            auto *app=static_cast<ButtonApp *>(ctx); app->events.push_back(e);
            if(app->close_on_press && e.type==Type::Press)
                static_cast<ESP_Brookesia_PhoneApp &>(*app).close();
        },this);
        return create_ok;
    }
    bool onDestroy() override { assert(!buttons().off(listener)); return true; }
};
static ESP_Brookesia_PhoneApp &life(ButtonApp &a) { return static_cast<ESP_Brookesia_PhoneApp &>(a); }
static size_t count(const ButtonApp &a, Type type) {
    size_t n=0;for(const auto &e:a.events) if(e.type==type)++n;return n;
}
static void run(ButtonApp &a) { assert(life(a).init() && life(a).run()); crystal_app_dispatch_buttons(&a); }
static void recognition() {
    CrystalButtonRecognizer r;
    assert(!r.sample(false,0,1).count && !r.sample(false,1000,1).count);
    r.sample(true,1010,1);r.sample(false,1020,1);r.sample(true,1030,1);
    assert(!r.sample(true,1060,1).count && r.state().ready);
    r.sample(false,1100,1);r.sample(true,1110,1);r.sample(false,1120,1);
    assert(!r.sample(false,1149,1).count);
    auto b=r.sample(false,1150,1);assert(b.count==3 && b.events[0].type==Type::Falling);
    assert(b.events[1].type==Type::Press && b.events[2].type==Type::Change);
    r.sample(true,1200,1);r.sample(false,1210,1);r.sample(true,1220,1);
    assert(!r.sample(true,1249,1).count);b=r.sample(true,1250,1);
    assert(b.count==4 && b.events[0].type==Type::Rising && b.events[1].type==Type::Release);
    assert(b.events[3].type==Type::Click && b.events[3].held_ms==70);
    r.sample(false,1300,1);r.sample(false,1330,1);r.sample(true,2130,1);
    b=r.sample(true,2160,1);assert(b.events[3].type==Type::LongPress && b.events[3].held_ms==800);
    CrystalButtonRecognizer wrapped;uint32_t base=UINT32_MAX-100;
    wrapped.sample(true,base,1);wrapped.sample(true,base+30,1);
    wrapped.sample(false,base+40,1);wrapped.sample(false,base+70,1);
    wrapped.sample(true,base+100,1);b=wrapped.sample(true,base+130,1);
    assert(b.events[3].type==Type::Click && b.events[3].held_ms==30);
    CrystalRestartHold hold;CrystalButtonRecognizer reboot;
    for(uint32_t t=0;t<=5200;t+=10) {
        bool level=t<100 || t>=5160;
        int32_t remaining=hold.sample(!level,t);
        auto events=reboot.sample(level,t,1,remaining==0);
        for(size_t i=0;i<events.count;++i) {
            assert(events.events[i].type!=Type::Click && events.events[i].type!=Type::LongPress);
            if(events.events[i].type==Type::Cancel) assert(events.events[i].reason==CrystalButtonCancelReason::Restart);
        }
    }
    assert(!reboot.state().ready);
    // Switching focus during debounce cannot transfer the held button.
    CrystalButtonRecognizer switch_during_debounce;
    switch_during_debounce.sample(true,0,1);switch_during_debounce.sample(true,30,1);
    switch_during_debounce.sample(false,100,1);
    b=switch_during_debounce.sample(false,130,2);
    assert(b.count==3 && b.events[1].epoch==1);
    switch_during_debounce.sample(true,200,2);b=switch_during_debounce.sample(true,230,2);
    assert(b.count==4 && b.events[3].epoch==1);
}
static void routing() {
    backend();arm(0);ButtonApp a,b;run(a);assert(life(b).init() && life(b).run());
    assert(a.listener && b.listener);CrystalButtonState state;
    assert(a.buttons().state(CrystalButtonId::Gpio2,&state));
    assert(!b.buttons().state(CrystalButtonId::Gpio2,&state));
    press(100);release(200);crystal_app_dispatch_buttons(&a);
    assert(count(a,Type::Click)==1 && b.events.empty());
    press(300);crystal_app_dispatch_buttons(&a);assert(life(a).pause());
    assert(a.events.back().type==Type::Cancel && a.events.back().reason==CrystalButtonCancelReason::FocusLost);
    crystal_app_dispatch_buttons(&b);release(400);crystal_app_dispatch_buttons(&b);
    assert(b.events.empty());press(500);release(600);crystal_app_dispatch_buttons(&b);
    assert(count(b,Type::Click)==1);
    press(700);release(800);assert(life(a).resume());crystal_app_dispatch_buttons(&a);
    assert(count(a,Type::Click)==1);
    press(900);unsigned late=0;
    auto late_id=a.buttons().on(CrystalButtonId::Gpio2,kCrystalButtonAllEvents,
        [](const CrystalButtonEvent &,void *v){++*static_cast<unsigned *>(v);},&late);
    release(1000);crystal_app_dispatch_buttons(&a);assert(!late);
    press(1100);release(1200);crystal_app_dispatch_buttons(&a);assert(late==7);
    assert(a.buttons().off(late_id) && !a.buttons().off(late_id));
    crystal_app_cancel_button_focus();press(1300);release(1400);crystal_app_dispatch_buttons(&a);
    assert(count(a,Type::Click)==3);
    press(1500);crystal_app_dispatch_buttons(&a);
    sample(false,6530,true);release(6600);crystal_app_dispatch_buttons(&a);
    assert(a.events.back().type==Type::Cancel && a.events.back().reason==CrystalButtonCancelReason::Restart);
    assert(count(a,Type::LongPress)==0 && count(a,Type::Click)==3);
    assert(life(a).close() && life(b).close());
}
static void mutations() {
    backend();arm(0);ButtonApp a;run(a);a.buttons().clear();
    struct Context { ButtonApp *app; uint32_t first=0,second=0; unsigned hits=0; } c{&a};
    c.first=a.buttons().on(CrystalButtonId::Gpio2,kCrystalButtonAllEvents,
        [](const CrystalButtonEvent &,void *p){auto &c=*static_cast<Context *>(p);++c.hits;
            assert(c.app->buttons().off(c.first)); assert(c.app->buttons().off(c.second));},&c);
    c.second=a.buttons().on(CrystalButtonId::Gpio2,kCrystalButtonAllEvents,
        [](const CrystalButtonEvent &,void *){assert(false);});
    press(100);release(200);crystal_app_dispatch_buttons(&a);assert(c.hits==1);
    for(size_t i=0;i<CrystalButtons::kMaxListeners;++i)
        assert(a.buttons().on(CrystalButtonId::Gpio2,kCrystalButtonAllEvents,[](const CrystalButtonEvent &,void *){}));
    assert(!a.buttons().on(CrystalButtonId::Gpio2,kCrystalButtonAllEvents,[](const CrystalButtonEvent &,void *){}));
    assert(life(a).close());assert(life(a).run());crystal_app_dispatch_buttons(&a);
    a.close_on_press=true;press(300);release(400);crystal_app_dispatch_buttons(&a);
    assert(count(a,Type::Click)==0 && a.events.back().type==Type::Cancel);
    assert(life(a).close());
    ButtonApp failed;failed.create_ok=false;assert(life(failed).init() && !life(failed).run());
    assert(!failed.buttons().off(failed.listener));
}
static void overflow() {
    backend();arm(0);ButtonApp a;run(a);press(100);crystal_app_dispatch_buttons(&a);release(200);
    for(uint32_t t=300;t<=1100;t+=200){press(t);release(t+100);}
    crystal_app_dispatch_buttons(&a);
    assert(count(a,Type::Cancel)==1 && a.events.back().reason==CrystalButtonCancelReason::Overflow);
    assert(count(a,Type::Click)==0);arm(1400);press(1500);release(1600);crystal_app_dispatch_buttons(&a);
    assert(count(a,Type::Click)==1);assert(life(a).close());
}
int main() { recognition();routing();mutations();overflow();no_leaks();
    puts("PASS: debounce, edges, click/long-release, restart, wrap, foreground routing, teardown, mutation and overflow"); }
'''

def compile_test(temp, source, name='check', extra_sources=(), extra_flags=()):
    for filename, content in [('esp_brookesia.hpp', BROOKESIA), ('esp_log.h',LOG),('nvs.h',NVS),('lvgl.h',LVGL)]:
        (temp/filename).write_text(content)
    (temp/(name+'.cpp')).write_text(source)
    command=['c++','-std=c++17','-Wall','-Wextra','-fsanitize=address,undefined','-fno-omit-frame-pointer', '-I',str(temp)]
    for component in ('crystal_app','crystal_hal','crystal_package'):
        command += ['-I',str(ROOT/'components'/component/'include')]
    command += [str(ROOT/'components/crystal_app/src/crystal_app.cpp'),str(ROOT/'components/crystal_app/src/crystal_buttons.cpp'),
                str(ROOT/'components/crystal_package/src/crystal_resources.cpp'),str(ROOT/'sim/screenshots/package_stubs.cpp'),
                str(temp/(name+'.cpp')),*map(str,extra_sources),*extra_flags,'-o',str(temp/name)]
    subprocess.run(command,check=True)
    subprocess.run([str(temp/name)],check=True)

SHELL = r'''
#include <cassert>
#include <cstdio>
#include <cstddef>
struct lv_timer_t {};
struct CrystalApp {};
static CrystalApp a,b,unregistered;
struct Manager { CrystalApp *active=&a;CrystalApp *getActiveApp(){return active;} };
struct Phone { Manager manager;Manager &getManager(){return manager;} };
static Phone phone,*s_phone=&phone;
static bool s_switching,s_modal_open,s_quick_settings_open,s_keyboard_open,boot;
static size_t s_system_page_depth;
enum class CardTransitionPhase {Idle,Dragging};
static struct {CardTransitionPhase phase=CardTransitionPhase::Idle;} s_card_transition;
static bool crystal_boot_screen_active(){return boot;}
static size_t crystal_registry_installed_count(){return 2;}
static CrystalApp *crystal_registry_installed_app(size_t i){return i ? &b : &a;}
static CrystalApp *received;
static void crystal_app_dispatch_buttons(CrystalApp *app){received=app;}
'''
SHELL_CHECK = r'''
int main(){
    app_button_timer(nullptr);assert(received==&a);
    s_keyboard_open=true;app_button_timer(nullptr);assert(received==&a);
    for(auto *flag:{&s_switching,&s_modal_open,&s_quick_settings_open,&boot}){
        *flag=true;app_button_timer(nullptr);assert(!received);*flag=false;
    }
    s_system_page_depth=1;app_button_timer(nullptr);assert(!received);s_system_page_depth=0;
    s_card_transition.phase=CardTransitionPhase::Dragging;app_button_timer(nullptr);assert(!received);
    s_card_transition.phase=CardTransitionPhase::Idle;
    phone.manager.active=&b;app_button_timer(nullptr);assert(received==&b);
    phone.manager.active=&unregistered;app_button_timer(nullptr);assert(!received);
    phone.manager.active=nullptr;app_button_timer(nullptr);assert(!received);
    s_phone=nullptr;app_button_timer(nullptr);assert(!received);
    puts("PASS: shell foreground selection, overlays, transitions, keyboard and launcher gating");
}
'''

def main():
    with tempfile.TemporaryDirectory(prefix='crystal-buttons-') as directory:
        compile_test(Path(directory), CHECK[:CHECK.index('int main()')]+TEST)
        path=Path(directory)
        shell=(ROOT/'components/crystal_shell/src/crystal_shell.cpp').read_text()
        (path/'shell.cpp').write_text('#include <initializer_list>\n'+SHELL+function(shell,'static void app_button_timer(')+SHELL_CHECK)
        subprocess.run(['c++','-std=c++17','-fsanitize=address,undefined',str(path/'shell.cpp'),'-o',str(path/'shell')],check=True)
        subprocess.run([str(path/'shell')],check=True)

if __name__=='__main__': main()
