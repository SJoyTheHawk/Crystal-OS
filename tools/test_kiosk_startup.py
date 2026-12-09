#!/usr/bin/env python3
"""Check production shell startup selection and failure handling with host adapters."""
from pathlib import Path
import os
import subprocess
import tempfile
from test_shell_control_launch import function

ROOT = Path(__file__).resolve().parents[1]
FIXTURE = r'''
#include <cassert>
#include <cstring>
#include <cstdio>
#include <vector>
using std::size_t;
struct App {};
struct lv_timer_t {};
struct CrystalControlAction {};
struct lv_obj_t {};
struct lv_event_t {};
static lv_obj_t event_obj;
struct ESP_Brookesia_Gesture {
    lv_obj_t *getEventObj() { return &event_obj; }
    int getPressEventCode() { return 1; }
    int getPressingEventCode() { return 2; }
    int getReleaseEventCode() { return 3; }
};
struct Manager {
    ESP_Brookesia_Gesture gesture;
    App *active = nullptr;
    ESP_Brookesia_Gesture *getGesture() { return &gesture; }
    App *getActiveApp() { return active; }
};
struct ESP_Brookesia_Phone {
    Manager manager;
    Manager &getManager() { return manager; }
    bool registerAppEventCallback(void (*)(lv_event_t *), void *) { return true; }
};
static ESP_Brookesia_Phone *s_phone;
static ESP_Brookesia_Gesture *s_gesture;
static size_t s_current_index;
static const char *TAG = "startup-test";
static const char *kCurrentCardKey = "shell.card";
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
struct Storage {
    unsigned reads = 0, writes = 0;
    const char *saved = "weather";
    bool get(const char *, void *value, size_t *length) {
        ++reads; *length = strlen(saved) + 1; memcpy(value, saved, *length); return true;
    }
    bool set(const char *, const void *, size_t) { ++writes; return true; }
};
static Storage storage;
struct Hal { Storage *storage; };
static Hal test_hal{&storage};
Hal &hal() { return test_hal; }
static std::vector<const char *> ids;
size_t crystal_registry_installed_count() { return ids.size(); }
const char *crystal_registry_installed_id(size_t i) { return i < ids.size() ? ids[i] : nullptr; }
static std::vector<size_t> attempts;
static std::vector<bool> results;
static App target, unrelated;
static bool indicators;
static bool start_card(size_t index) {
    attempts.push_back(index);
    bool ok = results.at(attempts.size() - 1);
    if (ok) { s_phone->manager.active = &target; s_current_index = index; }
    return ok;
}
bool init_indicator_overlay() { indicators = true; return true; }
void on_installed_app_removed(size_t) {}
void shell_consume_back() {}
void crystal_keyboard_show() {}
void crystal_keyboard_hide_for() {}
void on_gesture_press(lv_event_t *) {}
void on_gesture_pressing(lv_event_t *) {}
void on_gesture_release(lv_event_t *) {}
void on_app_event(lv_event_t *) {}
void app_button_timer(lv_timer_t *) {}
static lv_timer_t timer;
lv_timer_t *lv_timer_create(void (*)(lv_timer_t *), int, void *) { return &timer; }
void lv_obj_add_event_cb(lv_obj_t *, void (*)(lv_event_t *), int, void *) {}
void *lv_disp_get_default() { return nullptr; }
void crystal_ui_metrics_start(void *) {}
void crystal_registry_set_removed_hook(void (*)(size_t)) {}
void crystal_app_set_shell_back_hook(void (*)()) {}
void crystal_app_set_button_backend(std::initializer_list<int>) {}
static int crystal_hal_button_available, crystal_hal_button_state, crystal_hal_button_poll,
           crystal_hal_button_set_epoch, crystal_hal_button_now_ms;
struct CrystalUI { static void set_focus_hooks(void (*)(), void (*)()) {} };
'''
CHECK = r'''
static void reset(ESP_Brookesia_Phone &phone) {
    phone.manager.active = nullptr; attempts.clear(); results = {true}; indicators = false;
    storage.reads = storage.writes = 0;
    ids = {"clock"};
}
int main() {
    ESP_Brookesia_Phone phone;
    reset(phone);
    assert(!crystal_shell_init(nullptr));
    ids.clear(); assert(!crystal_shell_init(&phone)); assert(attempts.empty());
    reset(phone);
#if CONFIG_CRYSTAL_MODE_KIOSK
    ids = {"weather"}; assert(!crystal_shell_init(&phone)); assert(attempts.empty());
    ids = {"clock", "weather"}; assert(!crystal_shell_init(&phone)); assert(attempts.empty());
    reset(phone);
    assert(crystal_shell_init(&phone));
    assert(attempts == std::vector<size_t>{0});
    assert(persist_current_card());
    assert(storage.reads == 0 && storage.writes == 0);
#else
    ids = {"clock", "weather"};
    assert(crystal_shell_init(&phone));
    assert(attempts == std::vector<size_t>{1});
    assert(persist_current_card()); assert(storage.reads == 1 && storage.writes == 1);
    reset(phone); ids = {"clock", "weather"}; results = {false, true};
    assert(crystal_shell_init(&phone));
    assert((attempts == std::vector<size_t>{1, 0}));
    reset(phone); ids = {"clock", "weather"}; results = {false, false};
    assert(!crystal_shell_init(&phone)); assert(!indicators);
#endif
    // A failed initial launch must fail even if another app remains foreground.
    reset(phone); results = {false}; phone.manager.active = &unrelated;
    assert(!crystal_shell_init(&phone)); assert(!indicators);
    assert(attempts == std::vector<size_t>{0});
    puts("PASS: startup selection, saved-state isolation, catalog guards and launch failure propagation");
}
'''


def main():
    source = (ROOT / 'components/crystal_shell/src/crystal_shell.cpp').read_text()
    production = '\n'.join(function(source, signature) for signature in (
        'bool persist_current_card()', 'size_t load_current_index()',
        'bool crystal_shell_init(ESP_Brookesia_Phone *phone)',
    ))
    with tempfile.TemporaryDirectory(prefix='crystal-kiosk-startup-') as directory:
        work = Path(directory)
        (work / 'check.cpp').write_text(FIXTURE + production + CHECK)
        for kiosk in (0, 1):
            executable = work / f'check-{kiosk}'
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17',
                            '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                            f'-DCONFIG_CRYSTAL_MODE_KIOSK={kiosk}',
                            '-DCONFIG_CRYSTAL_KIOSK_APP="clock"',
                            str(work / 'check.cpp'), '-o', str(executable)], check=True)
            subprocess.run([str(executable)], check=True)


if __name__ == '__main__':
    main()
