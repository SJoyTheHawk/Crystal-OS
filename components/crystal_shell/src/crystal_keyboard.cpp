/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */

#include "crystal_shell.hpp"

#include <string.h>

#include "lvgl.h"

namespace {
// Both boards use a 4-inch square panel. Preserve the S3 keyboard's physical
// geometry at P4's 720px resolution (1.5x the S3's 480px), including key gaps
// and the bottom edge inset, rather than shrinking its physical key height.
// The home pill hides while typing, so only a small edge inset is needed.
// Reduce the reserved band with that inset to keep the key heights unchanged.
#if CONFIG_IDF_TARGET_ESP32P4
constexpr lv_coord_t kKeyboardBandHeight = 273;
constexpr lv_coord_t kBottomSafe = 12;
constexpr lv_coord_t kKeyPadding = 6;
constexpr lv_coord_t kKeyColumnGap = 3;
constexpr lv_coord_t kFieldMargin = 12;
#else
constexpr lv_coord_t kKeyboardBandHeight = 182;
constexpr lv_coord_t kBottomSafe = 8;
constexpr lv_coord_t kKeyPadding = 4;
constexpr lv_coord_t kKeyColumnGap = 2;
constexpr lv_coord_t kFieldMargin = 8;
#endif
constexpr lv_coord_t kKeyboardHeight = kKeyboardBandHeight - kBottomSafe;
constexpr uint32_t kRevealAnimMs = 250;
constexpr uint8_t kPressedKeyScalePercent = 6;
constexpr lv_opa_t kPressedKeyDarken = 32;

#define KEY (LV_BTNMATRIX_CTRL_CLICK_TRIG | LV_BTNMATRIX_CTRL_NO_REPEAT | 1)
#define WIDE_KEY (LV_BTNMATRIX_CTRL_CLICK_TRIG | LV_BTNMATRIX_CTRL_NO_REPEAT | 2)

// Every plane uses the same row count and relative widths (10/9/9/5). Only the
// key caps change, so switching planes never moves delete, space, cursor, or
// Done. Plane order follows iOS: letters -> 123 -> #+= -> back to letters.
static const char *kLowerMap[] = {
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", LV_SYMBOL_BACKSPACE, "\n",
    "123", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
};
static const char *kUpperMap[] = {
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", LV_SYMBOL_BACKSPACE, "\n",
    "123", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
};
// Digits and everyday punctuation. Row 3 leads to the symbols plane and row 4
// returns to letters, so the two plane keys never collide.
static const char *kNumberMap[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "-", "/", ":", ";", "(", ")", "$", "&", "@", "\n",
    "#+=", ".", ",", "?", "!", "'", "\"", "%", LV_SYMBOL_BACKSPACE, "\n",
    "abc", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
};
// Brackets, maths, and the remaining ASCII punctuation. Together the number and
// symbol planes reach every printable ASCII symbol.
static const char *kSymbolMap[] = {
    "[", "]", "{", "}", "#", "^", "*", "+", "=", "~", "\n",
    "_", "\\", "|", "<", ">", "`", "$", "&", "@", "\n",
    "123", ".", ",", "?", "!", "'", ":", ";", LV_SYMBOL_BACKSPACE, "\n",
    "abc", LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, ""
};

// One control map serves every plane because the geometry is identical.
static const lv_btnmatrix_ctrl_t kControls[] = {
    KEY, KEY, KEY, KEY, KEY, KEY, KEY, KEY, KEY, KEY,
    KEY, KEY, KEY, KEY, KEY, KEY, KEY, KEY, KEY,
    KEY, KEY, KEY, KEY, KEY, KEY, KEY, KEY, KEY,
    WIDE_KEY, WIDE_KEY, KEY | 6, WIDE_KEY, WIDE_KEY,
};

#undef KEY
#undef WIDE_KEY

lv_obj_t *s_keyboard = nullptr;
lv_obj_t *s_field = nullptr;
lv_obj_t *s_viewport = nullptr;
lv_obj_t *s_tap_root = nullptr;
lv_coord_t s_viewport_height = 0;
// Phase 11 edit begin: preserve viewport state while the keyboard owns the layout.
lv_coord_t s_viewport_scroll_y = 0;
bool s_viewport_was_scrollable = false;
bool s_viewport_resized = false;
lv_dir_t s_viewport_scroll_dir = LV_DIR_NONE;
bool s_viewport_was_elastic = false;
bool s_viewport_was_momentum = false;
bool s_tap_root_was_clickable = false;
bool s_hiding = false;
bool s_dismiss_pending = false;
// Phase 11 edit end.

// Lets a caller re-lay out around the keyboard band. The keyboard closes through
// several paths (Done, Cancel, background tap, field deletion), so a dialog that
// moves with the keyboard needs one notification point rather than four.
crystal_keyboard_state_cb_t s_state_cb = nullptr;
void *s_state_user_data = nullptr;

// Returns the plane a cap switches to, or -1 when the cap is not a plane key.
int plane_for_key(const char *text)
{
    if (text == nullptr) return -1;
    if (!strcmp(text, "abc")) return LV_KEYBOARD_MODE_TEXT_LOWER;
    if (!strcmp(text, "ABC")) return LV_KEYBOARD_MODE_TEXT_UPPER;
    if (!strcmp(text, "123")) return LV_KEYBOARD_MODE_SPECIAL;
    if (!strcmp(text, "#+=")) return LV_KEYBOARD_MODE_USER_1;
    return -1;
}

bool is_control_key(const char *text)
{
    return text != nullptr &&
           (plane_for_key(text) >= 0 ||
            !strcmp(text, LV_SYMBOL_BACKSPACE) || !strcmp(text, LV_SYMBOL_LEFT) ||
            !strcmp(text, LV_SYMBOL_RIGHT));
}

// Extend only the bottom edge: LVGL's object click padding alone does not
// extend the individual button-matrix keys into the unused bottom inset.
void bottom_edge_hit_test(lv_event_t *event)
{
    auto *hit = lv_event_get_hit_test_info(event);
    lv_area_t area{};
    lv_obj_get_coords(lv_event_get_target(event), &area);
    hit->res = hit->point->x >= area.x1 && hit->point->x <= area.x2 &&
               hit->point->y >= area.y1 && hit->point->y <= area.y2 + kBottomSafe;
}

void bottom_edge_key_event(lv_event_t *event)
{
    auto *indev = lv_indev_get_act();
    if (indev == nullptr || lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER) return;
    auto *keyboard = lv_event_get_target(event);
    lv_point_t point{};
    lv_indev_get_point(indev, &point);
    lv_area_t area{};
    lv_obj_get_coords(keyboard, &area);
    if (point.x < area.x1 || point.x > area.x2 || point.y < area.y1 ||
            point.y > area.y2 + kBottomSafe) {
        lv_btnmatrix_set_selected_btn(keyboard, LV_BTNMATRIX_BTN_NONE);
        return;
    }
    if (point.y <= area.y2) return;

    // Read the current plane's actual geometry. Split gaps at their midpoints
    // so sliding sideways still selects the key under the finger.
    auto *matrix = reinterpret_cast<lv_btnmatrix_t *>(keyboard);
    if (matrix->btn_cnt == 0) return;
    const uint16_t last = matrix->btn_cnt - 1;
    uint16_t first = last;
    while (first > 0 && matrix->button_areas[first - 1].y1 ==
                          matrix->button_areas[last].y1) --first;
    const lv_coord_t x = point.x - area.x1;
    for (uint16_t id = first; id <= last; ++id) {
        if (id == last || x <= (matrix->button_areas[id].x2 +
                                matrix->button_areas[id + 1].x1) / 2) {
            lv_btnmatrix_set_selected_btn(keyboard, id);
            return;
        }
    }
}

// The stock handler only understands abc/ABC/1#, so a fourth plane needs its own
// dispatch. Plane keys are consumed here; everything else falls through to LVGL.
void key_event_cb(lv_event_t *event)
{
    lv_obj_t *keyboard = static_cast<lv_obj_t *>(lv_event_get_target(event));
    const uint16_t id = lv_btnmatrix_get_selected_btn(keyboard);
    if (id == LV_BTNMATRIX_BTN_NONE) return;
    const int plane = plane_for_key(lv_btnmatrix_get_btn_text(keyboard, id));
    if (plane >= 0) {
        lv_keyboard_set_mode(keyboard, static_cast<lv_keyboard_mode_t>(plane));
        return;
    }
    lv_keyboard_def_event_cb(event);
}

void style_key_cb(lv_event_t *event)
{
    auto *dsc = static_cast<lv_obj_draw_part_dsc_t *>(lv_event_get_draw_part_dsc(event));
    if (dsc == nullptr || dsc->class_p != &lv_btnmatrix_class ||
            dsc->type != LV_BTNMATRIX_DRAW_PART_BTN) return;

    lv_obj_t *keyboard = static_cast<lv_obj_t *>(lv_event_get_target(event));
    const char *text = lv_btnmatrix_get_btn_text(keyboard, static_cast<uint16_t>(dsc->id));
    const bool pressed = lv_obj_has_state(keyboard, LV_STATE_PRESSED) &&
                         lv_btnmatrix_get_selected_btn(keyboard) == dsc->id;
    dsc->rect_dsc->radius = 5;
    dsc->rect_dsc->border_width = 0;
    dsc->rect_dsc->shadow_width = 1;
    dsc->rect_dsc->shadow_ofs_y = 1;
    dsc->rect_dsc->shadow_color = lv_color_hex(0x73767d);
    dsc->label_dsc->color = lv_color_hex(0x111214);
    lv_color_t key_color;
    if (text != nullptr && !strcmp(text, LV_SYMBOL_OK)) {
        key_color = lv_color_hex(0x087bdb);
        dsc->label_dsc->color = lv_color_white();
    } else if (is_control_key(text)) {
        key_color = lv_color_hex(0xadb1b8);
    } else {
        key_color = lv_color_hex(0xf7f7f8);
    }
    dsc->rect_dsc->bg_color = pressed ? lv_color_darken(key_color, kPressedKeyDarken) : key_color;

    if (pressed && dsc->draw_area != nullptr) {
        lv_area_t keyboard_area{};
        lv_obj_get_coords(keyboard, &keyboard_area);
        const lv_coord_t width = lv_area_get_width(dsc->draw_area);
        const lv_coord_t height = lv_area_get_height(dsc->draw_area);
        const lv_coord_t expand_x = LV_MAX(1, static_cast<lv_coord_t>(
            width * kPressedKeyScalePercent / 200));
        const lv_coord_t expand_y = LV_MAX(1, static_cast<lv_coord_t>(
            height * kPressedKeyScalePercent / 200));
        dsc->draw_area->x1 = LV_MAX(keyboard_area.x1,
                                    static_cast<lv_coord_t>(dsc->draw_area->x1 - expand_x));
        dsc->draw_area->y1 = LV_MAX(keyboard_area.y1,
                                    static_cast<lv_coord_t>(dsc->draw_area->y1 - expand_y));
        dsc->draw_area->x2 = LV_MIN(keyboard_area.x2,
                                    static_cast<lv_coord_t>(dsc->draw_area->x2 + expand_x));
        dsc->draw_area->y2 = LV_MIN(keyboard_area.y2,
                                    static_cast<lv_coord_t>(dsc->draw_area->y2 + expand_y));
    }
}

void watched_object_deleted(lv_event_t *event)
{
    lv_obj_t *deleted = static_cast<lv_obj_t *>(lv_event_get_target(event));
    if (deleted == s_field) s_field = nullptr;
    if (deleted == s_viewport) s_viewport = nullptr;
    if (deleted == s_tap_root) { s_tap_root = nullptr; s_tap_root_was_clickable = false; }
    if (!s_hiding) crystal_keyboard_hide();
}

// Deleting the keyboard inside its own READY/CANCEL makes lv_event_send return
// LV_RES_INV, and LVGL then skips the matching send to the textarea. Field-level
// listeners depend on that second send, so the delete has to happen after the
// dispatch unwinds.
void keyboard_close_async(void *)
{
    s_dismiss_pending = false;
    crystal_keyboard_hide();
}

void keyboard_close_event(lv_event_t *)
{
    if (!s_dismiss_pending && lv_async_call(keyboard_close_async, nullptr) == LV_RES_OK)
        s_dismiss_pending = true;
}

bool is_descendant_of(lv_obj_t *object, lv_obj_t *ancestor)
{
    for (auto *current = object; current != nullptr; current = lv_obj_get_parent(current)) {
        if (current == ancestor) return true;
    }
    return false;
}

void outside_tap_event(lv_event_t *event)
{
    if (s_keyboard == nullptr || s_hiding || s_dismiss_pending) return;
    lv_obj_t *target = lv_event_get_target(event);
    if (is_descendant_of(target, s_field) || lv_obj_check_type(target, &lv_textarea_class)) return;

    // Observe the click before its action. A focus action cancels this pending
    // dismissal; other controls finish their action before the viewport restores.
    keyboard_close_event(event);
}

void set_outside_tap_events(lv_obj_t *object, bool enabled)
{
    if (object == nullptr) return;
    if (enabled) {
        if (object == s_tap_root || lv_obj_has_flag(object, LV_OBJ_FLAG_CLICKABLE))
            lv_obj_add_event_cb(object, outside_tap_event,
                static_cast<lv_event_code_t>(LV_EVENT_CLICKED | LV_EVENT_PREPROCESS), nullptr);
    } else {
        lv_obj_remove_event_cb(object, outside_tap_event);
    }
    const uint32_t count = lv_obj_get_child_cnt(object);
    for (uint32_t i = 0; i < count; ++i) set_outside_tap_events(lv_obj_get_child(object, i), enabled);
}

void center_covered_field()
{
    if (s_field == nullptr || s_viewport == nullptr || s_keyboard == nullptr) return;
    lv_obj_update_layout(s_keyboard);
    // Phase 11 edit begin: calculate a bounded reveal from the real top of the form.
    // Start from the real top of the form. Focus events can leave LVGL's
    // automatic scroll position at the bottom after the viewport is resized;
    // using that position as the basis for another delta hides the whole form.
    lv_obj_scroll_to_y(s_viewport, 0, LV_ANIM_OFF);
    lv_obj_update_layout(s_viewport);
    lv_area_t field_area{};
    lv_area_t keyboard_area{};
    lv_obj_get_coords(s_field, &field_area);
    lv_obj_get_coords(s_keyboard, &keyboard_area);
    lv_area_t viewport_area{};
    lv_obj_get_coords(s_viewport, &viewport_area);
    const lv_coord_t margin = kFieldMargin;
    const lv_coord_t safe_top = viewport_area.y1 + margin;
    const lv_coord_t safe_bottom = keyboard_area.y1 - margin;
    lv_coord_t delta = 0;
    if (field_area.y2 > safe_bottom) delta = static_cast<lv_coord_t>(field_area.y2 - safe_bottom);
    else if (field_area.y1 < safe_top) delta = static_cast<lv_coord_t>(field_area.y1 - safe_top);
    if (delta == 0) return;

    const lv_coord_t current = lv_obj_get_scroll_y(s_viewport);
    // LVGL exposes scroll_top as the current offset and scroll_bottom as the
    // remaining range. Their sum is the actual maximum scroll position.
    const lv_coord_t maximum = LV_MAX(0, static_cast<lv_coord_t>(
        lv_obj_get_scroll_top(s_viewport) + lv_obj_get_scroll_bottom(s_viewport)));
    const lv_coord_t target = LV_CLAMP(0, static_cast<lv_coord_t>(current + delta), maximum);
    lv_obj_set_style_anim_time(s_viewport, kRevealAnimMs, LV_PART_MAIN);
    lv_obj_scroll_to_y(s_viewport, target, LV_ANIM_ON);
    // Phase 11 edit end.
}
} // namespace

bool crystal_keyboard_show(lv_obj_t *field, lv_obj_t *viewport)
{
    if (field == nullptr || viewport == nullptr) return false;
    // The click requesting focus must not also dismiss the keyboard, including
    // when it is already open or switches to another field.
    if (s_dismiss_pending) lv_async_call_cancel(keyboard_close_async, nullptr);
    s_dismiss_pending = false;
    if (s_keyboard != nullptr && s_field == field) return true;

    // Moving between fields in one form must not restore and shrink the viewport
    // again. Apart from making the form jump under the active touch, that layout
    // change can leave focus on the field that moved beneath the pointer. Rebind
    // the existing keyboard in place, matching the stable behavior of the dense
    // IP Settings form.
    if (s_keyboard != nullptr && s_viewport == viewport) {
        lv_obj_t *previous = s_field;
        if (previous != nullptr && previous != viewport) {
            lv_obj_remove_event_cb(previous, watched_object_deleted);
            lv_event_send(previous, LV_EVENT_DEFOCUSED, nullptr);
        }
        s_field = field;
        lv_keyboard_set_textarea(s_keyboard, field);
        lv_obj_add_event_cb(field, watched_object_deleted, LV_EVENT_DELETE, nullptr);
        center_covered_field();
        return true;
    }

    crystal_keyboard_hide();

    s_field = field;
    s_viewport = viewport;
    // Phase 11 edit begin: save all viewport state before keyboard rebinding.
    s_viewport_height = lv_obj_get_height(viewport);
    s_viewport_scroll_y = lv_obj_get_scroll_y(viewport);
    s_viewport_was_scrollable = lv_obj_has_flag(viewport, LV_OBJ_FLAG_SCROLLABLE);
    s_viewport_scroll_dir = lv_obj_get_scroll_dir(viewport);
    s_viewport_was_elastic = lv_obj_has_flag(viewport, LV_OBJ_FLAG_SCROLL_ELASTIC);
    s_viewport_was_momentum = lv_obj_has_flag(viewport, LV_OBJ_FLAG_SCROLL_MOMENTUM);
    s_viewport_resized = false;

    // Announced before the viewport is measured so a listener that moves itself
    // clear of the band is measured where it ends up, not where it started.
    if (s_state_cb != nullptr) s_state_cb(true, s_state_user_data);
    lv_obj_update_layout(viewport);

    const lv_coord_t display_height = lv_disp_get_ver_res(nullptr);
    const lv_coord_t display_width = lv_disp_get_hor_res(nullptr);
    lv_area_t viewport_area{};
    lv_obj_get_coords(viewport, &viewport_area);
    const lv_coord_t keyboard_top = static_cast<lv_coord_t>(display_height - kKeyboardBandHeight);
    // Only clip a viewport the keyboard would actually cover. Shrinking one that
    // already fits would stretch it and drag its top edge off position.
    if (viewport_area.y2 >= keyboard_top) {
        const lv_coord_t free_height = LV_MAX(1, keyboard_top - viewport_area.y1);
        lv_obj_set_height(viewport, free_height);
        lv_obj_update_layout(viewport);
        lv_area_t resized_area{};
        lv_obj_get_coords(viewport, &resized_area);
        if (resized_area.y1 != viewport_area.y1) {
            lv_obj_set_y(viewport, static_cast<lv_coord_t>(lv_obj_get_y(viewport) +
                         viewport_area.y1 - resized_area.y1));
        }
        lv_obj_add_flag(viewport, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(viewport, LV_DIR_VER);
        // Prevent elastic/momentum effects while revealing a field.
        lv_obj_clear_flag(viewport, LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_MOMENTUM);
        s_viewport_resized = true;
    }

    s_keyboard = lv_keyboard_create(lv_layer_top());
#if CONFIG_CRYSTAL_MODE_KIOSK
    crystal_shell_admin_surface_attach(s_keyboard);
#endif
    if (s_keyboard == nullptr) {
        crystal_keyboard_hide();
        return false;
    }
    lv_keyboard_set_map(s_keyboard, LV_KEYBOARD_MODE_TEXT_LOWER, kLowerMap, kControls);
    lv_keyboard_set_map(s_keyboard, LV_KEYBOARD_MODE_TEXT_UPPER, kUpperMap, kControls);
    lv_keyboard_set_map(s_keyboard, LV_KEYBOARD_MODE_SPECIAL, kNumberMap, kControls);
    lv_keyboard_set_map(s_keyboard, LV_KEYBOARD_MODE_USER_1, kSymbolMap, kControls);
    lv_keyboard_set_mode(s_keyboard, LV_KEYBOARD_MODE_TEXT_LOWER);
    // Replace the stock dispatch so the #+= plane key is not typed as literal text.
    lv_obj_remove_event_cb(s_keyboard, lv_keyboard_def_event_cb);
    lv_obj_add_event_cb(s_keyboard, key_event_cb, LV_EVENT_VALUE_CHANGED, nullptr);
    lv_keyboard_set_popovers(s_keyboard, false);
    lv_keyboard_set_textarea(s_keyboard, field);
    lv_obj_set_size(s_keyboard, display_width, kKeyboardHeight);
    lv_obj_align(s_keyboard, LV_ALIGN_BOTTOM_MID, 0, -kBottomSafe);
    lv_obj_set_ext_click_area(s_keyboard, kBottomSafe);
    lv_obj_add_flag(s_keyboard, LV_OBJ_FLAG_ADV_HITTEST);
    lv_obj_add_event_cb(s_keyboard, bottom_edge_hit_test, LV_EVENT_HIT_TEST, nullptr);
    // Correct selection after stock hit testing, then before release dispatch.
    lv_obj_add_event_cb(s_keyboard, bottom_edge_key_event, LV_EVENT_PRESSED, nullptr);
    lv_obj_add_event_cb(s_keyboard, bottom_edge_key_event, LV_EVENT_PRESSING, nullptr);
    lv_obj_add_event_cb(s_keyboard, bottom_edge_key_event,
        static_cast<lv_event_code_t>(LV_EVENT_RELEASED | LV_EVENT_PREPROCESS), nullptr);
    lv_obj_set_style_bg_color(s_keyboard, lv_color_hex(0xd1d3d9), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_keyboard, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_border_width(s_keyboard, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(s_keyboard, 0, LV_PART_MAIN);
    lv_obj_set_style_pad_all(s_keyboard, kKeyPadding, LV_PART_MAIN);
    lv_obj_set_style_pad_row(s_keyboard, kKeyPadding, LV_PART_MAIN);
    lv_obj_set_style_pad_column(s_keyboard, kKeyColumnGap, LV_PART_MAIN);
    lv_obj_set_style_text_font(s_keyboard,
#if CONFIG_IDF_TARGET_ESP32P4
                               &lv_font_montserrat_24,
#else
                               &lv_font_montserrat_16,
#endif
                               LV_PART_ITEMS);
    lv_obj_add_event_cb(s_keyboard, style_key_cb, LV_EVENT_DRAW_PART_BEGIN, nullptr);
    lv_obj_add_event_cb(s_keyboard, keyboard_close_event, LV_EVENT_READY, nullptr);
    lv_obj_add_event_cb(s_keyboard, keyboard_close_event, LV_EVENT_CANCEL, nullptr);
    lv_obj_add_event_cb(field, watched_object_deleted, LV_EVENT_DELETE, nullptr);
    if (viewport != field) lv_obj_add_event_cb(viewport, watched_object_deleted, LV_EVENT_DELETE, nullptr);
    s_tap_root = viewport;
    s_tap_root_was_clickable = lv_obj_has_flag(s_tap_root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_tap_root, LV_OBJ_FLAG_CLICKABLE);
    set_outside_tap_events(s_tap_root, true);
    crystal_shell_set_keyboard_open(true);
    center_covered_field();
    return true;
}

void crystal_keyboard_hide()
{
    if (s_hiding) return;
    s_hiding = true;
    if (s_dismiss_pending) lv_async_call_cancel(keyboard_close_async, nullptr);
    s_dismiss_pending = false;
    crystal_shell_set_keyboard_open(false);
    if (s_tap_root != nullptr) {
        set_outside_tap_events(s_tap_root, false);
        if (!s_tap_root_was_clickable) lv_obj_clear_flag(s_tap_root, LV_OBJ_FLAG_CLICKABLE);
    }
    s_tap_root = nullptr;
    s_tap_root_was_clickable = false;
    // The indev reset below aborts LVGL's normal focus handoff. Defocus the old
    // field explicitly so its cursor cannot remain visible after rebinding.
    if (s_field != nullptr) {
        lv_event_send(s_field, LV_EVENT_DEFOCUSED, nullptr);
        // The keyboard is not click-focusable, so the pointer still remembers
        // this field as last_pressed. Forget it along with its visual focus;
        // otherwise tapping the same field again skips LV_EVENT_FOCUSED.
        if (s_field != nullptr) lv_indev_reset(nullptr, s_field);
    }
    if (s_viewport != nullptr) {
        lv_obj_remove_event_cb(s_viewport, watched_object_deleted);
        if (s_viewport_resized) {
            lv_obj_set_height(s_viewport, s_viewport_height);
            if (!s_viewport_was_scrollable) lv_obj_clear_flag(s_viewport, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_set_scroll_dir(s_viewport, s_viewport_scroll_dir);
            if (s_viewport_was_elastic) lv_obj_add_flag(s_viewport, LV_OBJ_FLAG_SCROLL_ELASTIC);
            else lv_obj_clear_flag(s_viewport, LV_OBJ_FLAG_SCROLL_ELASTIC);
            if (s_viewport_was_momentum) lv_obj_add_flag(s_viewport, LV_OBJ_FLAG_SCROLL_MOMENTUM);
            else lv_obj_clear_flag(s_viewport, LV_OBJ_FLAG_SCROLL_MOMENTUM);
            // Restore the original scroll position after teardown.
            lv_obj_update_layout(s_viewport);
            const lv_coord_t maximum = LV_MAX(0, static_cast<lv_coord_t>(
                lv_obj_get_scroll_top(s_viewport) + lv_obj_get_scroll_bottom(s_viewport)));
            lv_obj_scroll_to_y(s_viewport, LV_CLAMP(0, s_viewport_scroll_y, maximum), LV_ANIM_OFF);
        }
    }
    // Phase 11 edit end.
    s_viewport_resized = false;
    if (s_field != nullptr && s_field != s_viewport) {
        lv_obj_remove_event_cb(s_field, watched_object_deleted);
    }
    if (s_keyboard != nullptr) {
        lv_obj_t *keyboard = s_keyboard;
        lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
        lv_indev_reset(nullptr, keyboard);
        lv_obj_del(keyboard);
    }
    s_keyboard = nullptr;
    s_field = nullptr;
    s_viewport = nullptr;
    s_hiding = false;
    if (s_state_cb != nullptr) s_state_cb(false, s_state_user_data);
}

void crystal_keyboard_hide_for(lv_obj_t *root)
{
    for (auto *object = s_field; object != nullptr; object = lv_obj_get_parent(object)) {
        if (object == root) { crystal_keyboard_hide(); return; }
    }
}

void crystal_keyboard_set_state_cb(crystal_keyboard_state_cb_t callback, void *user_data)
{
    s_state_cb = callback;
    s_state_user_data = user_data;
}

bool crystal_keyboard_is_open()
{
    return s_keyboard != nullptr;
}

lv_coord_t crystal_keyboard_top()
{
    return s_keyboard == nullptr ? lv_disp_get_ver_res(nullptr) : crystal_keyboard_reserved_top();
}

lv_coord_t crystal_keyboard_reserved_top()
{
    return static_cast<lv_coord_t>(lv_disp_get_ver_res(nullptr) - kKeyboardBandHeight);
}
