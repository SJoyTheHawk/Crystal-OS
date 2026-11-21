#!/usr/bin/env python3
"""Test production hold timing and shell callbacks with GPIO/LVGL doubles."""
from pathlib import Path
import subprocess
import tempfile
from test_backend_idle import function

ROOT = Path(__file__).resolve().parents[1]
STUBS = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "crystal_restart_hold.hpp"
using lv_coord_t = int32_t;
struct lv_timer_t {};
struct lv_obj_t { bool hidden = false; int width = 216; int lift = 0; };
static lv_obj_t home, catcher, countdown;
static lv_obj_t *s_home_pill = &home, *s_home_pill_catcher = &catcher;
static lv_obj_t *s_restart_hold_pill = &countdown;
static bool s_keyboard_open, s_restart_hold_active, s_restart_pending;
static bool s_home_gesture_active, settled;
static int s_home_pill_feedback;
static int32_t remaining;
static int restarts, activity;
constexpr int kHomePillWidth = 216, kHomePillInset = 10;
constexpr int LV_OBJ_FLAG_HIDDEN = 1, LV_OPA_TRANSP = 0, LV_ALIGN_BOTTOM_MID = 0;
#define ESP_LOGD(...) ((void)0)
static int32_t crystal_hal_restart_hold_remaining_ms() { return remaining; }
static void lv_obj_add_flag(lv_obj_t *o, int) { o->hidden = true; }
static void lv_obj_clear_flag(lv_obj_t *o, int) { o->hidden = false; }
static void lv_obj_move_foreground(lv_obj_t *) {}
static void lv_obj_set_width(lv_obj_t *o, int width) { o->width = width; }
static void lv_obj_align(lv_obj_t *o, int, int, int lift) { o->lift = lift; }
static void *lv_disp_get_default() { return &home; }
static void lv_disp_trig_activity(void *) { ++activity; }
static void home_pill_settle_anim(void *, int32_t) {}
static void lv_anim_del(void *, void (*)(void *, int32_t)) { settled = true; }
static void apply_home_pill_feedback(int lift, int) { home.lift = lift; }
static void esp_restart() {
    assert(home.hidden && catcher.hidden && countdown.hidden);
    ++restarts;
}
'''
CHECKS = r'''
static void arm(CrystalRestartHold &hold, uint32_t base = 0) {
    assert(hold.sample(false, base) == -1);
    assert(hold.sample(false, base + 30) == -1);
}
static void reset_ui(bool keyboard = false) {
    home = {}; catcher = {}; countdown = {}; countdown.hidden = true;
    s_keyboard_open = keyboard; s_restart_hold_active = s_restart_pending = false;
    s_home_gesture_active = true; settled = false; restarts = activity = 0;
    remaining = -1; update_home_pill();
}
static void tick(int32_t value) { remaining = value; restart_hold_timer(nullptr); }
int main() {
    CrystalRestartHold hold;
    // Holding through boot cannot initiate an endless reboot loop.
    assert(hold.sample(true, 0) == -1);
    assert(hold.sample(true, 10000) == -1);
    assert(hold.sample(false, 10010) == -1);
    assert(hold.sample(true, 10020) == -1); // Release bounce does not arm it.
    arm(hold, 10030);
    assert(hold.sample(true, 10100) == -1);
    assert(hold.sample(true, 10129) == -1);
    assert(hold.sample(true, 10130) == 5000);
    assert(hold.sample(true, 12630) == 2500);
    assert(hold.sample(false, 15129) == -1); // Cancel 1 ms before expiry.
    assert(hold.sample(false, 20000) == -1);
    // Short presses cannot accumulate into a restart.
    for (uint32_t t = 20100; t < 21100; t += 100) {
        assert(hold.sample(true, t) == -1);
        assert(hold.sample(false, t + 10) == -1);
    }
    assert(hold.sample(true, 22000) == -1);
    assert(hold.sample(true, 22030) == 5000);
    assert(hold.sample(true, 27029) == 1);
    assert(hold.sample(true, 27030) == 0);
    assert(hold.sample(false, 27031) == 0); // Already committed.

    CrystalRestartHold released_at_deadline;
    arm(released_at_deadline);
    released_at_deadline.sample(true, 100);
    assert(released_at_deadline.sample(true, 130) == 5000);
    assert(released_at_deadline.sample(false, 5130) == -1);
    CrystalRestartHold irregular;
    arm(irregular);
    assert(irregular.sample(true, 100) == -1);
    assert(irregular.sample(true, 145) == 5000);
    assert(irregular.sample(true, 2400) == 2745);
    assert(irregular.sample(true, 9000) == 0);
    CrystalRestartHold wrapped;
    const uint32_t base = UINT32_MAX - 100;
    arm(wrapped, base);
    assert(wrapped.sample(true, base + 40) == -1);
    assert(wrapped.sample(true, base + 70) == 5000);
    assert(wrapped.sample(true, base + 5070) == 0);

    reset_ui(); tick(5000);
    assert(home.hidden && catcher.hidden && !countdown.hidden && countdown.width == 216);
    assert(settled && !s_home_gesture_active && activity == 1);
    tick(2500); assert(countdown.width == 108 && countdown.lift == -10);
    tick(1); assert(countdown.width == 1 && !countdown.hidden);
    tick(-1);
    assert(!home.hidden && !catcher.hidden && countdown.hidden && restarts == 0);
    assert(home.width == 216);
    reset_ui(true); tick(5000);
    assert(!countdown.hidden && home.hidden && catcher.hidden);
    tick(-1); assert(countdown.hidden && home.hidden && catcher.hidden && restarts == 0);
    // Opening and closing the keyboard cannot restore the normal pill mid-hold.
    reset_ui(); tick(5000);
    s_keyboard_open = true; update_home_pill();
    assert(home.hidden && !countdown.hidden);
    s_keyboard_open = false; update_home_pill();
    assert(home.hidden && !countdown.hidden);
    tick(-1); assert(!home.hidden && !catcher.hidden);
    tick(5000); assert(countdown.width == 216);
    tick(0); assert(countdown.hidden && home.hidden && restarts == 0);
    restart_hold_timer(nullptr); assert(restarts == 1);
    puts("PASS: debounce, cancellation, 5-second timing, startup-held guard, wrap, pill shrink, keyboard restoration and restart ordering");
}
'''

def main():
    shell = (ROOT / 'components/crystal_shell/src/crystal_shell.cpp').read_text()
    selected = '\n'.join(function(shell, signature) for signature in (
        'void update_home_pill()', 'void restart_hold_timer(lv_timer_t *)'))
    with tempfile.TemporaryDirectory(prefix='crystal-restart-hold-') as directory:
        path = Path(directory)
        source = path / 'check.cpp'
        source.write_text(STUBS + selected + CHECKS)
        binary = path / 'check'
        subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-I',
                        str(ROOT / 'components/crystal_hal/include'),
                        str(source), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)

if __name__ == '__main__':
    main()
