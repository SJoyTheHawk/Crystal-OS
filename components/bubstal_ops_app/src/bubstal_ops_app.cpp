/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "bubstal_ops_app.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#endif

LV_IMG_DECLARE(bubstal_ops_icon);
extern "C" void bubstal_ops_icon_prepare(void);

#ifdef ESP_PLATFORM
extern const uint8_t bubstal_test_frame_start[] asm("_binary_test_frame_720x448_jpg_start");
extern const uint8_t bubstal_test_frame_end[] asm("_binary_test_frame_720x448_jpg_end");
extern const uint8_t bubstal_test_patch_start[] asm("_binary_test_patch_128x128_jpg_start");
extern const uint8_t bubstal_test_patch_end[] asm("_binary_test_patch_128x128_jpg_end");
#else
static const uint8_t bubstal_test_frame_start[] = {0xFF, 0xD8, 0xFF, 0xD9};
static const uint8_t bubstal_test_patch_start[] = {0xFF, 0xD8, 0xFF, 0xD9};
#endif

namespace {
#ifdef ESP_PLATFORM
const char *TAG = "bubstal_ops";
#endif

constexpr lv_coord_t kTopHudHeight = 48;
constexpr lv_coord_t kStreamWidth = bubstal::kCrystalP4StreamWidth;   // 720
constexpr lv_coord_t kStreamHeight = bubstal::kCrystalP4StreamHeight; // 448
constexpr uint16_t kPatchX = 560;                                     // 16-aligned: 35 * 16
constexpr uint16_t kPatchY = 256;                                     // 16-aligned: 16 * 16
constexpr uint16_t kPatchW = 128;
constexpr uint16_t kPatchH = 128;

constexpr uint32_t kCursorAutoHideMs = 4000;
constexpr uint32_t kCursorAnimMs = 200;
constexpr uint32_t kDragThrottleMs = 30;
constexpr int kWheelStep = 360;

struct NumpadKeyDef {
    const char *label;
    const char *key;
    const char *code;
    const char *text;
    uint32_t bg_hex;
};

constexpr NumpadKeyDef kNumpadKeys[12] = {
    {"1", "1", "Digit1", "1", 0x1e293b},
    {"2", "2", "Digit2", "2", 0x1e293b},
    {"3", "3", "Digit3", "3", 0x1e293b},
    {"4", "4", "Digit4", "4", 0x1e293b},
    {"5", "5", "Digit5", "5", 0x1e293b},
    {"6", "6", "Digit6", "6", 0x1e293b},
    {"7", "7", "Digit7", "7", 0x1e293b},
    {"8", "8", "Digit8", "8", 0x1e293b},
    {"9", "9", "Digit9", "9", 0x1e293b},
    {"0", "0", "Digit0", "0", 0x1e293b},
    {LV_SYMBOL_BACKSPACE, "Backspace", "Backspace", "", 0x7f1d1d},
    {LV_SYMBOL_NEW_LINE, "Enter", "Enter", "", 0x047857},
};

inline void query_memory(uint32_t *out_sram, uint32_t *out_psram)
{
#ifdef ESP_PLATFORM
    if (out_sram) {
        *out_sram = static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    }
    if (out_psram) {
        *out_psram = static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
#else
    if (out_sram) *out_sram = 480000;
    if (out_psram) *out_psram = 30000000;
#endif
}

inline size_t test_frame_len()
{
#ifdef ESP_PLATFORM
    return static_cast<size_t>(bubstal_test_frame_end - bubstal_test_frame_start);
#else
    return sizeof(bubstal_test_frame_start);
#endif
}

inline size_t test_patch_len()
{
#ifdef ESP_PLATFORM
    return static_cast<size_t>(bubstal_test_patch_end - bubstal_test_patch_start);
#else
    return sizeof(bubstal_test_patch_start);
#endif
}

lv_obj_t *make_btn(lv_obj_t *parent, const char *text, lv_coord_t w, lv_coord_t h, uint32_t bg_hex,
                   const lv_font_t *font, lv_event_cb_t cb, void *user, lv_obj_t **out_lbl = nullptr)
{
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg_hex), 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x3b82f6), LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn, 8, 0);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    if (cb) {
        lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user);
    }

    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, text ? text : "");
    lv_obj_set_style_text_font(lbl, font ? font : &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(0xf8fafc), 0);
    lv_obj_center(lbl);
    if (out_lbl) *out_lbl = lbl;
    return btn;
}

uint32_t dot_color_for_state(bubstal::NetState st)
{
    switch (st) {
        case bubstal::NetState::Streaming: return 0x34d399;   // green
        case bubstal::NetState::ConfigError: return 0xf87171; // red
        case bubstal::NetState::Idle: return 0x94a3b8;        // slate
        default: return 0xf59e0b;                             // amber
    }
}

void anim_set_x_cb(void *var, int32_t v)
{
    if (var) lv_obj_set_x(static_cast<lv_obj_t *>(var), static_cast<lv_coord_t>(v));
}

void anim_set_y_cb(void *var, int32_t v)
{
    if (var) lv_obj_set_y(static_cast<lv_obj_t *>(var), static_cast<lv_coord_t>(v));
}

void animate_pos(lv_obj_t *obj, lv_coord_t target_x, lv_coord_t target_y, bool immediate)
{
    if (!obj) return;
    lv_anim_del(obj, anim_set_x_cb);
    lv_anim_del(obj, anim_set_y_cb);
    if (immediate) {
        lv_obj_set_pos(obj, target_x, target_y);
        return;
    }

    lv_anim_t ax;
    lv_anim_init(&ax);
    lv_anim_set_var(&ax, obj);
    lv_anim_set_exec_cb(&ax, anim_set_x_cb);
    lv_anim_set_values(&ax, lv_obj_get_x(obj), target_x);
    lv_anim_set_time(&ax, kCursorAnimMs);
    lv_anim_set_path_cb(&ax, lv_anim_path_ease_out);
    lv_anim_start(&ax);

    lv_anim_t ay;
    lv_anim_init(&ay);
    lv_anim_set_var(&ay, obj);
    lv_anim_set_exec_cb(&ay, anim_set_y_cb);
    lv_anim_set_values(&ay, lv_obj_get_y(obj), target_y);
    lv_anim_set_time(&ay, kCursorAnimMs);
    lv_anim_set_path_cb(&ay, lv_anim_path_ease_out);
    lv_anim_start(&ay);
}

void style_textarea(lv_obj_t *ta, const char *placeholder, size_t max_len, bool password_mode)
{
    lv_obj_set_style_text_font(ta, &lv_font_montserrat_14, 0);
    lv_obj_set_style_bg_color(ta, lv_color_hex(0x0f172a), 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(0xf8fafc), 0);
    lv_obj_set_style_border_width(ta, 1, 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(0x475569), 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(0x38bdf8), LV_STATE_FOCUSED);
    lv_obj_set_style_radius(ta, 8, 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(0x64748b), LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_bg_color(ta, lv_color_hex(0x38bdf8), LV_PART_CURSOR);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_max_length(ta, static_cast<uint32_t>(max_len));
    lv_textarea_set_placeholder_text(ta, placeholder);
    lv_textarea_set_password_mode(ta, password_mode);
}

} // namespace

BubstalOpsApp::BubstalOpsApp()
    : CrystalApp("Bubstal Ops", &bubstal_ops_icon)
{
    bubstal_ops_icon_prepare();
    setStartupBudget(250);
}

bool BubstalOpsApp::onCreate()
{
    query_memory(&free_sram_before_, &free_psram_before_);
    decode_count_ = 0;
    delta_applied_ = false;
    stream_has_frame_ = false;
    was_streaming_ = false;
    last_telemetry_ms_ = 0;
    take_over_local_ = false;
    touch_down_ = false;
    last_drag_ms_ = 0;
    last_touch_rx_ = -1;
    last_touch_ry_ = -1;
    last_cursor_seq_ = 0;
    last_cursor_seen_ms_ = 0;
    cursor_visible_ = false;
    devtools_cleared_count_ = 0;
    last_devtools_total_ = 0;
    last_devtools_msg_[0] = '\0';

    if (!decoder_.init(kStreamWidth, kStreamHeight)) {
#ifdef ESP_PLATFORM
        ESP_LOGE(TAG, "BubstalDecoder init failed");
#endif
        return false;
    }

    bubstal::load_config(state(), &cfg_);
    draft_cfg_ = cfg_;

    const lv_area_t area = getVisualArea();
    const lv_coord_t vis_w = lv_area_get_width(&area);
    const lv_coord_t vis_h = lv_area_get_height(&area);

    root_ = lv_obj_create(lv_scr_act());
    if (!root_ || !trackObject(root_)) {
        if (root_) {
            lv_obj_del(root_);
            root_ = nullptr;
        }
        decoder_.deinit();
        return false;
    }
    lv_obj_set_pos(root_, 0, 0);
    lv_obj_set_size(root_, vis_w, vis_h);
    lv_obj_set_style_bg_color(root_, lv_color_hex(0x0d1117), 0);
    lv_obj_set_style_border_width(root_, 0, 0);
    lv_obj_set_style_radius(root_, 0, 0);
    lv_obj_set_style_pad_all(root_, 0, 0);
    lv_obj_clear_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

    // 1. Top HUD (48 px)
    lv_obj_t *hud = lv_obj_create(root_);
    lv_obj_set_pos(hud, 0, 0);
    lv_obj_set_size(hud, vis_w, kTopHudHeight);
    lv_obj_set_style_bg_color(hud, lv_color_hex(0x161b22), 0);
    lv_obj_set_style_border_width(hud, 0, 0);
    lv_obj_set_style_radius(hud, 0, 0);
    lv_obj_set_style_pad_hor(hud, 12, 0);
    lv_obj_set_style_pad_ver(hud, 0, 0);
    lv_obj_clear_flag(hud, LV_OBJ_FLAG_SCROLLABLE);

    status_dot_ = lv_obj_create(hud);
    lv_obj_set_size(status_dot_, 12, 12);
    lv_obj_set_style_radius(status_dot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(status_dot_, 0, 0);
    lv_obj_set_style_bg_color(status_dot_, lv_color_hex(0xf59e0b), 0);
    lv_obj_align(status_dot_, LV_ALIGN_LEFT_MID, 0, 0);

    hud_title_ = lv_label_create(hud);
    lv_label_set_text(hud_title_, "Bubstal Ops");
    lv_label_set_long_mode(hud_title_, LV_LABEL_LONG_DOT);
    lv_obj_set_size(hud_title_, 266, 26);
    lv_obj_set_style_text_font(hud_title_, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(hud_title_, lv_color_hex(0xf1f5f9), 0);
    lv_obj_align(hud_title_, LV_ALIGN_LEFT_MID, 20, 0);

    hud_metrics_ = lv_label_create(hud);
    lv_label_set_text(hud_metrics_, "0.0 FPS | 0 KB/s");
    lv_obj_set_width(hud_metrics_, 164);
    lv_obj_set_style_text_align(hud_metrics_, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_style_text_font(hud_metrics_, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(hud_metrics_, lv_color_hex(0x38bdf8), 0);
    lv_obj_align(hud_metrics_, LV_ALIGN_RIGHT_MID, -228, 0);

    btn_devtools_ = make_btn(hud, "! 0", 54, 32, 0x334155, &lv_font_montserrat_14,
                             on_devtools_clicked, this, &devtools_badge_lbl_);
    lv_obj_align(btn_devtools_, LV_ALIGN_RIGHT_MID, -168, 0);

    btn_settings_ = make_btn(hud, LV_SYMBOL_SETTINGS " Cfg", 82, 32, 0x334155, &lv_font_montserrat_14,
                             on_settings_clicked, this);
    lv_obj_align(btn_settings_, LV_ALIGN_RIGHT_MID, -80, 0);

    btn_reconnect_ = make_btn(hud, LV_SYMBOL_REFRESH " Retry", 74, 32, 0x2563eb, &lv_font_montserrat_14,
                              on_reconnect_clicked, this);
    lv_obj_align(btn_reconnect_, LV_ALIGN_RIGHT_MID, 0, 0);

    // 2. Remote Chromium Viewport (720 x 448)
    viewport_ = lv_obj_create(root_);
    lv_obj_set_pos(viewport_, 0, kTopHudHeight);
    lv_obj_set_size(viewport_, vis_w, kStreamHeight);
    lv_obj_set_style_bg_color(viewport_, lv_color_black(), 0);
    lv_obj_set_style_border_width(viewport_, 0, 0);
    lv_obj_set_style_border_color(viewport_, lv_color_hex(0x007aff), 0);
    lv_obj_set_style_radius(viewport_, 0, 0);
    lv_obj_set_style_pad_all(viewport_, 0, 0);
    lv_obj_clear_flag(viewport_, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(viewport_, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(viewport_, on_viewport_touch, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(viewport_, on_viewport_touch, LV_EVENT_PRESSING, this);
    lv_obj_add_event_cb(viewport_, on_viewport_touch, LV_EVENT_RELEASED, this);
    lv_obj_add_event_cb(viewport_, on_viewport_touch, LV_EVENT_PRESS_LOST, this);

    std::memset(&canvas_dsc_, 0, sizeof(canvas_dsc_));
    canvas_dsc_.header.cf = LV_IMG_CF_TRUE_COLOR;
    canvas_dsc_.header.w = decoder_.width();
    canvas_dsc_.header.h = decoder_.height();
    canvas_dsc_.data_size = static_cast<uint32_t>(decoder_.canvas_bytes());
    canvas_dsc_.data = decoder_.canvas_fb();

    canvas_img_ = lv_img_create(viewport_);
    lv_obj_set_pos(canvas_img_, 0, 0);
    lv_obj_set_size(canvas_img_, kStreamWidth, kStreamHeight);
    lv_img_set_src(canvas_img_, &canvas_dsc_);
    lv_obj_clear_flag(canvas_img_, LV_OBJ_FLAG_CLICKABLE);

    // AI Cursor sprite + label pill (non-clickable children of viewport_)
    cursor_dot_ = lv_obj_create(viewport_);
    lv_obj_set_size(cursor_dot_, 14, 14);
    lv_obj_set_style_radius(cursor_dot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(cursor_dot_, lv_color_hex(0x06b6d4), 0);
    lv_obj_set_style_border_width(cursor_dot_, 2, 0);
    lv_obj_set_style_border_color(cursor_dot_, lv_color_hex(0xffffff), 0);
    lv_obj_set_style_pad_all(cursor_dot_, 0, 0);
    lv_obj_clear_flag(cursor_dot_, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(cursor_dot_, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_HIDDEN);

    cursor_pill_ = lv_obj_create(viewport_);
    lv_obj_set_size(cursor_pill_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(cursor_pill_, lv_color_hex(0x0f172a), 0);
    lv_obj_set_style_bg_opa(cursor_pill_, 225, 0);
    lv_obj_set_style_border_width(cursor_pill_, 1, 0);
    lv_obj_set_style_border_color(cursor_pill_, lv_color_hex(0x22d3ee), 0);
    lv_obj_set_style_radius(cursor_pill_, 8, 0);
    lv_obj_set_style_pad_hor(cursor_pill_, 8, 0);
    lv_obj_set_style_pad_ver(cursor_pill_, 3, 0);
    lv_obj_clear_flag(cursor_pill_, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(cursor_pill_, LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_HIDDEN);

    cursor_label_ = lv_label_create(cursor_pill_);
    lv_label_set_text(cursor_label_, "AI");
    lv_obj_set_style_text_font(cursor_label_, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(cursor_label_, lv_color_hex(0xf8fafc), 0);
    lv_obj_clear_flag(cursor_label_, LV_OBJ_FLAG_CLICKABLE);

    // 3. Bottom Control & OTP Numpad Dock (184..224 px)
    const lv_coord_t dock_y = kTopHudHeight + kStreamHeight;
    const lv_coord_t dock_h = std::max<lv_coord_t>(168, vis_h - dock_y);
    dock_ = lv_obj_create(root_);
    lv_obj_set_pos(dock_, 0, dock_y);
    lv_obj_set_size(dock_, vis_w, dock_h);
    lv_obj_set_style_bg_color(dock_, lv_color_hex(0x111827), 0);
    lv_obj_set_style_border_width(dock_, 0, 0);
    lv_obj_set_style_radius(dock_, 0, 0);
    lv_obj_set_style_pad_hor(dock_, 14, 0);
    lv_obj_set_style_pad_ver(dock_, 10, 0);
    lv_obj_clear_flag(dock_, LV_OBJ_FLAG_SCROLLABLE);

    // Left controls column (296 px wide)
    btn_take_over_ = make_btn(dock_, "Take Over", 164, 46, 0x1e293b, &lv_font_montserrat_16,
                              on_take_over_clicked, this, &take_over_lbl_);
    lv_obj_set_pos(btn_take_over_, 0, 0);

    btn_scroll_up_ = make_btn(dock_, LV_SYMBOL_UP, 60, 46, 0x334155, &lv_font_montserrat_16,
                              on_scroll_up_clicked, this);
    lv_obj_set_pos(btn_scroll_up_, 172, 0);

    btn_scroll_dn_ = make_btn(dock_, LV_SYMBOL_DOWN, 60, 46, 0x334155, &lv_font_montserrat_16,
                              on_scroll_down_clicked, this);
    lv_obj_set_pos(btn_scroll_dn_, 236, 0);

    btn_key_tab_ = make_btn(dock_, "Tab", 94, 38, 0x334155, &lv_font_montserrat_14,
                            on_tab_clicked, this);
    lv_obj_set_pos(btn_key_tab_, 0, 54);

    btn_key_esc_ = make_btn(dock_, "Esc", 94, 38, 0x334155, &lv_font_montserrat_14,
                            on_esc_clicked, this);
    lv_obj_set_pos(btn_key_esc_, 101, 54);

    btn_keyframe_ = make_btn(dock_, "KeyF", 94, 38, 0x334155, &lv_font_montserrat_14,
                             on_keyframe_clicked, this);
    lv_obj_set_pos(btn_keyframe_, 202, 54);

    info_label_ = lv_label_create(dock_);
    lv_obj_set_pos(info_label_, 0, 100);
    lv_obj_set_size(info_label_, 296, 20);
    lv_label_set_long_mode(info_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(info_label_, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(info_label_, lv_color_hex(0xe2e8f0), 0);
    lv_label_set_text(info_label_, "Initializing HW JPEG + stream client...");

    mem_label_ = lv_label_create(dock_);
    lv_obj_set_pos(mem_label_, 0, 124);
    lv_obj_set_size(mem_label_, 296, 20);
    lv_label_set_long_mode(mem_label_, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(mem_label_, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(mem_label_, lv_color_hex(0x94a3b8), 0);
    lv_label_set_text(mem_label_, "Measuring SRAM / PSRAM...");

    // Right OTP Numpad column (4 x 3 grid at x=312, width 380)
    const lv_coord_t pad_x0 = 312;
    const lv_coord_t key_w = 90;
    const lv_coord_t key_h = 48;
    const lv_coord_t gap_x = 6;
    const lv_coord_t gap_y = 8;
    for (int i = 0; i < 12; ++i) {
        const int row = i / 4;
        const int col = i % 4;
        lv_obj_t *b = make_btn(dock_, kNumpadKeys[i].label, key_w, key_h, kNumpadKeys[i].bg_hex,
                               &lv_font_montserrat_20, on_numpad_btn_clicked, this);
        lv_obj_set_pos(b, pad_x0 + col * (key_w + gap_x), row * (key_h + gap_y));
        lv_obj_set_user_data(b, reinterpret_cast<void *>(static_cast<uintptr_t>(i)));
        numpad_btns_[i] = b;
    }

    lv_obj_update_layout(root_);

    if (!runFullFrameTest()) {
        lv_obj_set_style_bg_color(status_dot_, lv_color_hex(0xf87171), 0);
        lv_label_set_text(info_label_, "HW JPEG decode failed (check logs)");
    }

    if (!net_.start(&decoder_, cfg_)) {
#ifdef ESP_PLATFORM
        ESP_LOGE(TAG, "BubstalNet start failed");
#endif
        lv_obj_set_style_bg_color(status_dot_, lv_color_hex(0xf87171), 0);
        lv_label_set_text(info_label_, "BubstalNet start failed (check PSRAM)");
    }

    ui_timer_ = lv_timer_create(on_ui_timer, 16, this);
    pollStreamUi();
    return true;
}

bool BubstalOpsApp::runFullFrameTest()
{
    if (!net_.lockDecoder(250)) return false;
    uint32_t decode_us = 0;
    const size_t len = test_frame_len();
    const bool ok = decoder_.decode_and_blit_rect(
        0, 0, kStreamWidth, kStreamHeight, bubstal_test_frame_start, len, &decode_us);
    net_.unlockDecoder();
    if (!ok) return false;

    ++decode_count_;
    delta_applied_ = false;
    lv_img_cache_invalidate_src(&canvas_dsc_);
    lv_obj_invalidate(canvas_img_);
    updateTestTelemetry("FULL 720x448", decode_us, len);
    return true;
}

bool BubstalOpsApp::runDeltaPatchTest()
{
    if (!net_.lockDecoder(250)) return false;
    uint32_t decode_us = 0;
    const size_t len = test_patch_len();
    const bool ok = decoder_.decode_and_blit_rect(
        kPatchX, kPatchY, kPatchW, kPatchH, bubstal_test_patch_start, len, &decode_us);
    net_.unlockDecoder();
    if (!ok) return false;

    ++decode_count_;
    delta_applied_ = true;
    lv_img_cache_invalidate_src(&canvas_dsc_);
    const lv_area_t dirty = {
        static_cast<lv_coord_t>(kPatchX),
        static_cast<lv_coord_t>(kPatchY),
        static_cast<lv_coord_t>(kPatchX + kPatchW - 1),
        static_cast<lv_coord_t>(kPatchY + kPatchH - 1),
    };
    lv_obj_invalidate_area(canvas_img_, &dirty);
    updateTestTelemetry("DELTA 128x128", decode_us, len);
    return true;
}

void BubstalOpsApp::updateTestTelemetry(const char *stage, uint32_t decode_us, size_t jpeg_bytes)
{
    uint32_t sram_now = 0;
    uint32_t psram_now = 0;
    query_memory(&sram_now, &psram_now);

    char hud_buf[64];
    std::snprintf(hud_buf, sizeof(hud_buf), "%.2f ms | #%lu",
                  static_cast<double>(decode_us) / 1000.0,
                  static_cast<unsigned long>(decode_count_));
    if (hud_metrics_) lv_label_set_text(hud_metrics_, hud_buf);

    char info_buf[160];
    std::snprintf(info_buf, sizeof(info_buf),
                  "%s OK (%zu B, %lu us) | Patch=%s",
                  stage, jpeg_bytes, static_cast<unsigned long>(decode_us),
                  delta_applied_ ? "ON" : "OFF");
    if (info_label_) lv_label_set_text(info_label_, info_buf);

    char mem_buf[160];
    std::snprintf(mem_buf, sizeof(mem_buf),
                  "SRAM %lu B (d%ld) | PSRAM %lu KB",
                  static_cast<unsigned long>(sram_now),
                  static_cast<long>(sram_now) - static_cast<long>(free_sram_before_),
                  static_cast<unsigned long>(psram_now / 1024u));
    if (mem_label_) lv_label_set_text(mem_label_, mem_buf);

#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "%s | %s", info_buf, mem_buf);
#endif
}

void BubstalOpsApp::setTakeOver(bool active, bool send_ws)
{
    if (!active && touch_down_) {
        char mouse_buf[160];
        const int rx = (last_touch_rx_ >= 0) ? last_touch_rx_ : (bubstal::kDefaultRemoteWidth / 2);
        const int ry = (last_touch_ry_ >= 0) ? last_touch_ry_ : (bubstal::kDefaultRemoteHeight / 2);
        if (bubstal::format_mouse_json(mouse_buf, sizeof(mouse_buf), "mouseReleased", rx, ry, "left", 1) > 0) {
            (void)net_.sendText(mouse_buf);
        }
        touch_down_ = false;
    }

    take_over_local_ = active;
    if (send_ws) {
        char json[64];
        if (bubstal::format_take_over_json(json, sizeof(json), active) > 0) {
            (void)net_.sendText(json);
        }
    }

    if (btn_take_over_) {
        lv_obj_set_style_bg_color(btn_take_over_, lv_color_hex(active ? 0x007aff : 0x1e293b), 0);
    }
    if (take_over_lbl_) {
        lv_label_set_text(take_over_lbl_, active ? "Take Over ON" : "Take Over");
    }
    if (viewport_) {
        lv_obj_set_style_border_width(viewport_, active ? 2 : 0, 0);
    }
    if (active) {
        hideCursorOverlay();
    }
}

void BubstalOpsApp::sendWheel(int delta_y)
{
    if (!take_over_local_) {
        setTakeOver(true, true);
    }
    char json[160];
    if (bubstal::format_mouse_json(json, sizeof(json), "mouseWheel",
                                   bubstal::kDefaultRemoteWidth / 2,
                                   bubstal::kDefaultRemoteHeight / 2,
                                   "none", 0, 0, delta_y) > 0) {
        (void)net_.sendText(json);
    }
}

void BubstalOpsApp::sendRemoteKey(const char *key, const char *code, const char *text)
{
    if (!key || !code) return;
    if (!take_over_local_) {
        setTakeOver(true, true);
    }
    char json[160];
    if (bubstal::format_key_json(json, sizeof(json), "keyDown", key, code, text) > 0) {
        (void)net_.sendText(json);
    }
    if (bubstal::format_key_json(json, sizeof(json), "keyUp", key, code, "") > 0) {
        (void)net_.sendText(json);
    }
}

void BubstalOpsApp::handleViewportTouch(lv_event_code_t code, int vp_x, int vp_y, uint32_t now_ms)
{
    if (!take_over_local_ || settings_modal_ || devtools_modal_) {
        return;
    }

    const bubstal::Point2D remote = bubstal::map_viewport_to_remote(
        vp_x, vp_y, kStreamWidth, kStreamHeight,
        bubstal::kDefaultRemoteWidth, bubstal::kDefaultRemoteHeight);

    char json[160];
    if (code == LV_EVENT_PRESSED) {
        touch_down_ = true;
        last_drag_ms_ = now_ms;
        last_touch_rx_ = remote.x;
        last_touch_ry_ = remote.y;
        if (bubstal::format_mouse_json(json, sizeof(json), "mousePressed", remote.x, remote.y, "left", 1) > 0) {
            (void)net_.sendText(json);
        }
    } else if (code == LV_EVENT_PRESSING) {
        if (!touch_down_) return;
        if ((now_ms - last_drag_ms_) < kDragThrottleMs) return;
        if (remote.x == last_touch_rx_ && remote.y == last_touch_ry_) return;
        last_drag_ms_ = now_ms;
        last_touch_rx_ = remote.x;
        last_touch_ry_ = remote.y;
        if (bubstal::format_mouse_json(json, sizeof(json), "mouseMoved", remote.x, remote.y, "left", 1) > 0) {
            (void)net_.sendText(json);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (!touch_down_) return;
        touch_down_ = false;
        last_touch_rx_ = remote.x;
        last_touch_ry_ = remote.y;
        if (bubstal::format_mouse_json(json, sizeof(json), "mouseReleased", remote.x, remote.y, "left", 1) > 0) {
            (void)net_.sendText(json);
        }
    }
}

void BubstalOpsApp::hideCursorOverlay()
{
    if (cursor_dot_) {
        lv_anim_del(cursor_dot_, anim_set_x_cb);
        lv_anim_del(cursor_dot_, anim_set_y_cb);
        lv_obj_add_flag(cursor_dot_, LV_OBJ_FLAG_HIDDEN);
    }
    if (cursor_pill_) {
        lv_anim_del(cursor_pill_, anim_set_x_cb);
        lv_anim_del(cursor_pill_, anim_set_y_cb);
        lv_obj_add_flag(cursor_pill_, LV_OBJ_FLAG_HIDDEN);
    }
    cursor_visible_ = false;
}

void BubstalOpsApp::updateCursorOverlay(const bubstal::BubstalTelemetry &tele, uint32_t now_ms)
{
    if (!cursor_dot_ || !cursor_pill_ || !cursor_label_) return;

    if (take_over_local_) {
        if (cursor_visible_) hideCursorOverlay();
        return;
    }

    if (tele.has_cursor && tele.cursor_seq != last_cursor_seq_) {
        last_cursor_seq_ = tele.cursor_seq;
        last_cursor_seen_ms_ = now_ms;

        const bubstal::Point2D vp = bubstal::map_remote_to_viewport(
            tele.cursor_remote_x, tele.cursor_remote_y,
            kStreamWidth, kStreamHeight,
            bubstal::kDefaultRemoteWidth, bubstal::kDefaultRemoteHeight);

        char pill_txt[80];
        if (tele.cursor_action[0] != '\0' && tele.cursor_label[0] != '\0') {
            std::snprintf(pill_txt, sizeof(pill_txt), "%s: %s", tele.cursor_action, tele.cursor_label);
        } else if (tele.cursor_label[0] != '\0') {
            std::snprintf(pill_txt, sizeof(pill_txt), "%s", tele.cursor_label);
        } else if (tele.cursor_action[0] != '\0') {
            std::snprintf(pill_txt, sizeof(pill_txt), "%s", tele.cursor_action);
        } else {
            std::snprintf(pill_txt, sizeof(pill_txt), "AI");
        }
        lv_label_set_text(cursor_label_, pill_txt);
        lv_obj_update_layout(cursor_pill_);

        const lv_coord_t dot_x = static_cast<lv_coord_t>(std::clamp(vp.x - 7, 0, kStreamWidth - 14));
        const lv_coord_t dot_y = static_cast<lv_coord_t>(std::clamp(vp.y - 7, 0, kStreamHeight - 14));

        const lv_coord_t pill_w = std::max<lv_coord_t>(40, lv_obj_get_width(cursor_pill_));
        const lv_coord_t pill_h = std::max<lv_coord_t>(24, lv_obj_get_height(cursor_pill_));
        lv_coord_t pill_x = static_cast<lv_coord_t>(vp.x + 12);
        if (pill_x + pill_w > kStreamWidth - 4) {
            pill_x = static_cast<lv_coord_t>(std::max<int>(4, vp.x - pill_w - 10));
        }
        lv_coord_t pill_y = static_cast<lv_coord_t>(vp.y + 10);
        if (pill_y + pill_h > kStreamHeight - 4) {
            pill_y = static_cast<lv_coord_t>(std::max<int>(4, vp.y - pill_h - 8));
        }

        const bool first_show = !cursor_visible_;
        lv_obj_clear_flag(cursor_dot_, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(cursor_pill_, LV_OBJ_FLAG_HIDDEN);
        cursor_visible_ = true;

        animate_pos(cursor_dot_, dot_x, dot_y, first_show);
        animate_pos(cursor_pill_, pill_x, pill_y, first_show);
    } else if (cursor_visible_ && (now_ms - last_cursor_seen_ms_) >= kCursorAutoHideMs) {
        hideCursorOverlay();
    }
}

void BubstalOpsApp::updateDevtoolsBadge(uint32_t visible_errors)
{
    if (devtools_badge_lbl_) {
        char buf[24];
        std::snprintf(buf, sizeof(buf), "! %lu", static_cast<unsigned long>(visible_errors));
        lv_label_set_text(devtools_badge_lbl_, buf);
    }
    if (btn_devtools_) {
        lv_obj_set_style_bg_color(btn_devtools_,
                                  lv_color_hex(visible_errors > 0 ? 0xdc2626 : 0x334155), 0);
    }
}

void BubstalOpsApp::openDevtoolsModal()
{
    if (!root_ || devtools_modal_) return;
    closeSettingsModal();

    const lv_area_t area = getVisualArea();
    const lv_coord_t vis_w = lv_area_get_width(&area);
    const lv_coord_t vis_h = lv_area_get_height(&area);

    devtools_modal_ = lv_obj_create(root_);
    lv_obj_set_pos(devtools_modal_, 0, 0);
    lv_obj_set_size(devtools_modal_, vis_w, vis_h);
    lv_obj_set_style_bg_color(devtools_modal_, lv_color_hex(0x05080d), 0);
    lv_obj_set_style_bg_opa(devtools_modal_, 210, 0);
    lv_obj_set_style_border_width(devtools_modal_, 0, 0);
    lv_obj_set_style_radius(devtools_modal_, 0, 0);
    lv_obj_clear_flag(devtools_modal_, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *card = lv_obj_create(devtools_modal_);
    lv_obj_set_size(card, 540, 240);
    lv_obj_center(card);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x161b22), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0x334155), 0);
    lv_obj_set_style_radius(card, 12, 0);
    lv_obj_set_style_pad_all(card, 16, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(card);
    lv_label_set_text(title, LV_SYMBOL_WARNING "  DevTools Runtime Errors");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xf8fafc), 0);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, 0);

    devtools_msg_lbl_ = lv_label_create(card);
    lv_obj_set_width(devtools_msg_lbl_, 508);
    lv_label_set_long_mode(devtools_msg_lbl_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(devtools_msg_lbl_, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(devtools_msg_lbl_, lv_color_hex(0xcbd5e1), 0);
    lv_obj_align(devtools_msg_lbl_, LV_ALIGN_TOP_LEFT, 0, 40);

    const uint32_t vis_err = (last_devtools_total_ > devtools_cleared_count_)
                                 ? (last_devtools_total_ - devtools_cleared_count_)
                                 : 0;
    char msg_buf[192];
    if (vis_err == 0 || last_devtools_msg_[0] == '\0') {
        std::snprintf(msg_buf, sizeof(msg_buf),
                      "Unread errors: %lu (total %lu)\nNo recent runtime error message.",
                      static_cast<unsigned long>(vis_err),
                      static_cast<unsigned long>(last_devtools_total_));
    } else {
        std::snprintf(msg_buf, sizeof(msg_buf),
                      "Unread errors: %lu (total %lu)\nLatest: %s",
                      static_cast<unsigned long>(vis_err),
                      static_cast<unsigned long>(last_devtools_total_),
                      last_devtools_msg_);
    }
    lv_label_set_text(devtools_msg_lbl_, msg_buf);

    lv_obj_t *btn_clear = make_btn(card, "Clear Badge", 132, 40, 0x475569, &lv_font_montserrat_14,
                                   on_devtools_clear_clicked, this);
    lv_obj_align(btn_clear, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    lv_obj_t *btn_close = make_btn(card, "Close", 120, 40, 0x2563eb, &lv_font_montserrat_14,
                                   on_devtools_close_clicked, this);
    lv_obj_align(btn_close, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
}

void BubstalOpsApp::closeDevtoolsModal()
{
    if (devtools_modal_) {
        lv_obj_del(devtools_modal_);
        devtools_modal_ = nullptr;
        devtools_msg_lbl_ = nullptr;
    }
}

void BubstalOpsApp::refreshSettingsDraftLabels()
{
    if (btn_proto_) {
        lv_obj_t *lbl = lv_obj_get_child(btn_proto_, 0);
        if (lbl) {
            lv_label_set_text(lbl, draft_cfg_.use_delta_v1 ? "Proto: delta_v1" : "Proto: raw_jpeg");
        }
    }
    if (lbl_qual_val_) {
        char qbuf[24];
        std::snprintf(qbuf, sizeof(qbuf), "Q: %u", static_cast<unsigned>(draft_cfg_.quality));
        lv_label_set_text(lbl_qual_val_, qbuf);
    }
    if (lbl_fps_val_) {
        char fbuf[24];
        std::snprintf(fbuf, sizeof(fbuf), "FPS: %u", static_cast<unsigned>(draft_cfg_.fps));
        lv_label_set_text(lbl_fps_val_, fbuf);
    }
}

void BubstalOpsApp::openSettingsModal()
{
    if (!root_ || settings_modal_) return;
    closeDevtoolsModal();
    draft_cfg_ = cfg_;

    const lv_area_t area = getVisualArea();
    const lv_coord_t vis_w = lv_area_get_width(&area);
    const lv_coord_t vis_h = lv_area_get_height(&area);

    settings_modal_ = lv_obj_create(root_);
    lv_obj_set_pos(settings_modal_, 0, 0);
    lv_obj_set_size(settings_modal_, vis_w, vis_h);
    lv_obj_set_style_bg_color(settings_modal_, lv_color_hex(0x05080d), 0);
    lv_obj_set_style_bg_opa(settings_modal_, 220, 0);
    lv_obj_set_style_border_width(settings_modal_, 0, 0);
    lv_obj_set_style_radius(settings_modal_, 0, 0);
    lv_obj_set_style_pad_all(settings_modal_, 0, 0);
    lv_obj_clear_flag(settings_modal_, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *card = lv_obj_create(settings_modal_);
    lv_obj_set_pos(card, 12, 8);
    lv_obj_set_size(card, vis_w - 24, 344);
    lv_obj_set_style_bg_color(card, lv_color_hex(0x161b22), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0x334155), 0);
    lv_obj_set_style_radius(card, 12, 0);
    lv_obj_set_style_pad_all(card, 14, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(card);
    lv_label_set_text(title, "Server & Proxy Settings");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, lv_color_hex(0xf8fafc), 0);
    lv_obj_set_pos(title, 0, 4);

    lv_obj_t *btn_close = make_btn(card, "Close", 96, 34, 0x475569, &lv_font_montserrat_14,
                                   on_settings_close_clicked, this);
    lv_obj_align(btn_close, LV_ALIGN_TOP_RIGHT, 0, 0);

    // Server URL row (y=46)
    lv_obj_t *lbl_url = lv_label_create(card);
    lv_label_set_text(lbl_url, "Proxy/Server URL");
    lv_obj_set_style_text_font(lbl_url, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lbl_url, lv_color_hex(0x94a3b8), 0);
    lv_obj_set_pos(lbl_url, 0, 46);

    ta_url_ = lv_textarea_create(card);
    lv_obj_set_pos(ta_url_, 0, 66);
    lv_obj_set_size(ta_url_, 668, 40);
    style_textarea(ta_url_, "http://192.168.1.183:8787", sizeof(cfg_.server_url) - 1, false);
    lv_textarea_set_text(ta_url_, draft_cfg_.server_url);
    lv_obj_add_event_cb(ta_url_, on_settings_ta_focused, LV_EVENT_FOCUSED, this);
    lv_obj_add_event_cb(ta_url_, on_settings_ta_focused, LV_EVENT_CLICKED, this);

    // JWT row (y=114)
    lv_obj_t *lbl_jwt = lv_label_create(card);
    lv_label_set_text(lbl_jwt, "Bearer JWT Token");
    lv_obj_set_style_text_font(lbl_jwt, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lbl_jwt, lv_color_hex(0x94a3b8), 0);
    lv_obj_set_pos(lbl_jwt, 0, 114);

    ta_jwt_ = lv_textarea_create(card);
    lv_obj_set_pos(ta_jwt_, 0, 134);
    lv_obj_set_size(ta_jwt_, 576, 40);
    style_textarea(ta_jwt_, "Paste JWT bearer token", sizeof(cfg_.jwt_token) - 1, true);
    lv_textarea_set_text(ta_jwt_, draft_cfg_.jwt_token);
    lv_obj_add_event_cb(ta_jwt_, on_settings_ta_focused, LV_EVENT_FOCUSED, this);
    lv_obj_add_event_cb(ta_jwt_, on_settings_ta_focused, LV_EVENT_CLICKED, this);

    btn_jwt_reveal_ = make_btn(card, "Show", 84, 40, 0x334155, &lv_font_montserrat_14,
                               on_settings_jwt_reveal_clicked, this);
    lv_obj_set_pos(btn_jwt_reveal_, 584, 134);

    // Protocol + Quality + FPS + Self-Test row (y=186)
    btn_proto_ = make_btn(card, "Proto: delta_v1", 156, 40, 0x334155, &lv_font_montserrat_14,
                          on_settings_proto_clicked, this);
    lv_obj_set_pos(btn_proto_, 0, 186);

    lv_obj_t *btn_qm = make_btn(card, "-", 38, 40, 0x334155, &lv_font_montserrat_16,
                                on_settings_qual_delta_clicked, this);
    lv_obj_set_pos(btn_qm, 166, 186);
    lv_obj_set_user_data(btn_qm, reinterpret_cast<void *>(static_cast<intptr_t>(-5)));

    lbl_qual_val_ = lv_label_create(card);
    lv_obj_set_pos(lbl_qual_val_, 208, 198);
    lv_obj_set_width(lbl_qual_val_, 56);
    lv_obj_set_style_text_align(lbl_qual_val_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(lbl_qual_val_, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lbl_qual_val_, lv_color_hex(0xf8fafc), 0);

    lv_obj_t *btn_qp = make_btn(card, "+", 38, 40, 0x334155, &lv_font_montserrat_16,
                                on_settings_qual_delta_clicked, this);
    lv_obj_set_pos(btn_qp, 268, 186);
    lv_obj_set_user_data(btn_qp, reinterpret_cast<void *>(static_cast<intptr_t>(5)));

    lv_obj_t *btn_fm = make_btn(card, "-", 38, 40, 0x334155, &lv_font_montserrat_16,
                                on_settings_fps_delta_clicked, this);
    lv_obj_set_pos(btn_fm, 318, 186);
    lv_obj_set_user_data(btn_fm, reinterpret_cast<void *>(static_cast<intptr_t>(-3)));

    lbl_fps_val_ = lv_label_create(card);
    lv_obj_set_pos(lbl_fps_val_, 360, 198);
    lv_obj_set_width(lbl_fps_val_, 66);
    lv_obj_set_style_text_align(lbl_fps_val_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(lbl_fps_val_, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lbl_fps_val_, lv_color_hex(0xf8fafc), 0);

    lv_obj_t *btn_fp = make_btn(card, "+", 38, 40, 0x334155, &lv_font_montserrat_16,
                                on_settings_fps_delta_clicked, this);
    lv_obj_set_pos(btn_fp, 430, 186);
    lv_obj_set_user_data(btn_fp, reinterpret_cast<void *>(static_cast<intptr_t>(3)));

    lv_obj_t *btn_selftest = make_btn(card, "Self-Test", 112, 40, 0x0f766e, &lv_font_montserrat_14,
                                      on_settings_selftest_clicked, this);
    lv_obj_set_pos(btn_selftest, 556, 186);

    refreshSettingsDraftLabels();

    // Validation warning + Save row (y=244..316)
    settings_err_lbl_ = lv_label_create(card);
    lv_obj_set_pos(settings_err_lbl_, 0, 240);
    lv_obj_set_width(settings_err_lbl_, 508);
    lv_label_set_long_mode(settings_err_lbl_, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(settings_err_lbl_, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(settings_err_lbl_, lv_color_hex(0xf87171), 0);
    lv_label_set_text(settings_err_lbl_, "");

    lv_obj_t *btn_save = make_btn(card, LV_SYMBOL_OK " Save & Apply", 150, 44, 0x2563eb, &lv_font_montserrat_14,
                                  on_settings_save_clicked, this);
    lv_obj_align(btn_save, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

    // Embedded LVGL keyboard at bottom of modal (dark styled)
    settings_kb_ = lv_keyboard_create(settings_modal_);
    lv_obj_set_size(settings_kb_, vis_w - 16, std::max<lv_coord_t>(220, vis_h - 366));
    lv_obj_align(settings_kb_, LV_ALIGN_BOTTOM_MID, 0, -6);
    lv_obj_set_style_bg_color(settings_kb_, lv_color_hex(0x0f172a), 0);
    lv_obj_set_style_bg_opa(settings_kb_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(settings_kb_, 1, 0);
    lv_obj_set_style_border_color(settings_kb_, lv_color_hex(0x334155), 0);
    lv_obj_set_style_radius(settings_kb_, 10, 0);
    lv_obj_set_style_pad_all(settings_kb_, 6, 0);
    const lv_style_selector_t kb_items_checked =
        static_cast<lv_style_selector_t>(LV_PART_ITEMS) | static_cast<lv_style_selector_t>(LV_STATE_CHECKED);
    const lv_style_selector_t kb_items_pressed =
        static_cast<lv_style_selector_t>(LV_PART_ITEMS) | static_cast<lv_style_selector_t>(LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(settings_kb_, lv_color_hex(0x1e293b), LV_PART_ITEMS);
    lv_obj_set_style_bg_color(settings_kb_, lv_color_hex(0x334155), kb_items_checked);
    lv_obj_set_style_bg_color(settings_kb_, lv_color_hex(0x2563eb), kb_items_pressed);
    lv_obj_set_style_text_color(settings_kb_, lv_color_hex(0xf8fafc), LV_PART_ITEMS);
    lv_obj_set_style_text_color(settings_kb_, lv_color_hex(0xf8fafc), kb_items_checked);
    lv_obj_set_style_text_color(settings_kb_, lv_color_hex(0xf8fafc), kb_items_pressed);
    lv_obj_set_style_border_width(settings_kb_, 0, LV_PART_ITEMS);
    lv_obj_set_style_radius(settings_kb_, 6, LV_PART_ITEMS);
    lv_keyboard_set_textarea(settings_kb_, ta_url_);
    lv_obj_add_event_cb(settings_kb_, on_settings_kb_event, LV_EVENT_READY, this);
    lv_obj_add_event_cb(settings_kb_, on_settings_kb_event, LV_EVENT_CANCEL, this);
}

void BubstalOpsApp::closeSettingsModal()
{
    if (settings_modal_) {
        lv_obj_del(settings_modal_);
        settings_modal_ = nullptr;
        ta_url_ = nullptr;
        ta_jwt_ = nullptr;
        btn_jwt_reveal_ = nullptr;
        btn_proto_ = nullptr;
        lbl_qual_val_ = nullptr;
        lbl_fps_val_ = nullptr;
        settings_err_lbl_ = nullptr;
        settings_kb_ = nullptr;
    }
}

void BubstalOpsApp::applySettingsFromModal()
{
    if (!settings_modal_ || !ta_url_ || !ta_jwt_) return;

    const char *url_txt = lv_textarea_get_text(ta_url_);
    const char *jwt_txt = lv_textarea_get_text(ta_jwt_);

    bubstal::BubstalConfig next_cfg = draft_cfg_;
    std::snprintf(next_cfg.server_url, sizeof(next_cfg.server_url), "%s", url_txt ? url_txt : "");
    std::snprintf(next_cfg.jwt_token, sizeof(next_cfg.jwt_token), "%s", jwt_txt ? jwt_txt : "");

    const char *err = nullptr;
    if (!bubstal::validate_config(next_cfg, &err)) {
        if (settings_err_lbl_) {
            const bubstal::StreamEndpoints probe =
                bubstal::build_endpoints_from_base_url(next_cfg.server_url, "probe");
            if (probe.error && std::strcmp(probe.error, "loopback_disallowed_on_mcu") == 0) {
                lv_label_set_text(
                    settings_err_lbl_,
                    "Warning: 127.0.0.1 / localhost resolves to the ESP32-P4 itself. Enter your LAN proxy IP!");
            } else {
                lv_label_set_text(settings_err_lbl_, err ? err : "Invalid settings");
            }
        }
        return;
    }

    cfg_ = next_cfg;
    (void)bubstal::save_config(state(), cfg_);
    net_.updateConfig(cfg_);
    closeSettingsModal();
    pollStreamUi();
}

void BubstalOpsApp::pollStreamUi()
{
    bubstal::BubstalTelemetry tele{};
    net_.snapshotAndConsumeDirty(&tele);

    if (tele.dirty.any && canvas_img_) {
        stream_has_frame_ = true;
        lv_img_cache_invalidate_src(&canvas_dsc_);
        const lv_area_t dirty = {
            static_cast<lv_coord_t>(tele.dirty.x1),
            static_cast<lv_coord_t>(tele.dirty.y1),
            static_cast<lv_coord_t>(tele.dirty.x2),
            static_cast<lv_coord_t>(tele.dirty.y2),
        };
        lv_obj_invalidate_area(canvas_img_, &dirty);
    }

    const uint32_t now_ms = lv_tick_get();
    updateCursorOverlay(tele, now_ms);

    if (tele.net_state == bubstal::NetState::Streaming) {
        was_streaming_ = true;
    } else if (was_streaming_ && take_over_local_) {
        was_streaming_ = false;
        setTakeOver(false, false);
    }

    if (last_devtools_total_ != tele.devtools_error_count ||
        (tele.last_devtools_msg[0] != '\0' && std::strcmp(last_devtools_msg_, tele.last_devtools_msg) != 0)) {
        last_devtools_total_ = tele.devtools_error_count;
        if (tele.last_devtools_msg[0] != '\0') {
            std::snprintf(last_devtools_msg_, sizeof(last_devtools_msg_), "%s", tele.last_devtools_msg);
        }
        const uint32_t vis_err = (last_devtools_total_ > devtools_cleared_count_)
                                     ? (last_devtools_total_ - devtools_cleared_count_)
                                     : 0;
        updateDevtoolsBadge(vis_err);
    }

    if (last_telemetry_ms_ != 0 && (now_ms - last_telemetry_ms_) < 250u && !tele.dirty.any) {
        return;
    }
    last_telemetry_ms_ = now_ms;

    if (status_dot_) {
        lv_obj_set_style_bg_color(status_dot_, lv_color_hex(dot_color_for_state(tele.net_state)), 0);
    }

    if (hud_title_) {
        if (tele.page_title[0] != '\0') {
            lv_label_set_text(hud_title_, tele.page_title);
        } else if (tele.page_url[0] != '\0') {
            lv_label_set_text(hud_title_, tele.page_url);
        } else {
            char title_buf[96];
            std::snprintf(title_buf, sizeof(title_buf), "Bubstal Ops | %s",
                          bubstal::net_state_name(tele.net_state));
            lv_label_set_text(hud_title_, title_buf);
        }
    }

    if (stream_has_frame_ && hud_metrics_) {
        char metrics_buf[64];
        std::snprintf(metrics_buf, sizeof(metrics_buf), "%.1f FPS | %lu KB/s",
                      static_cast<double>(tele.fps_x10) / 10.0,
                      static_cast<unsigned long>(tele.rx_kbps));
        lv_label_set_text(hud_metrics_, metrics_buf);
    }

    const bool has_stream_activity =
        stream_has_frame_ || tele.net_state == bubstal::NetState::Streaming ||
        tele.net_state == bubstal::NetState::FetchTicket ||
        tele.net_state == bubstal::NetState::WsConnecting ||
        tele.net_state == bubstal::NetState::BackoffWait ||
        tele.net_state == bubstal::NetState::NetDown;

    if (has_stream_activity && info_label_ && mem_label_) {
        char info_buf[192];
        std::snprintf(info_buf, sizeof(info_buf),
                      "[%s] %s | dec %.2f ms",
                      tele.route_name[0] ? tele.route_name : "--",
                      tele.status_detail[0] ? tele.status_detail : bubstal::net_state_name(tele.net_state),
                      static_cast<double>(tele.last_decode_us) / 1000.0);
        lv_label_set_text(info_label_, info_buf);

        char mem_buf[192];
        std::snprintf(mem_buf, sizeof(mem_buf),
                      "F=%lu D=%lu N=%lu | %s | R=%lu",
                      static_cast<unsigned long>(tele.full_frames),
                      static_cast<unsigned long>(tele.delta_frames),
                      static_cast<unsigned long>(tele.noop_frames),
                      cfg_.use_delta_v1 ? "delta_v1" : "raw_jpeg",
                      static_cast<unsigned long>(tele.reconnect_count));
        lv_label_set_text(mem_label_, mem_buf);
    } else if (tele.net_state == bubstal::NetState::ConfigError && mem_label_) {
        char mem_buf[192];
        std::snprintf(mem_buf, sizeof(mem_buf),
                      "Config: %s",
                      tele.status_detail[0] ? tele.status_detail : "unconfigured");
        lv_label_set_text(mem_label_, mem_buf);
    }
}

void BubstalOpsApp::on_ui_timer(lv_timer_t *timer)
{
    auto *app = static_cast<BubstalOpsApp *>(timer ? timer->user_data : nullptr);
    if (app) {
        app->pollStreamUi();
    }
}

void BubstalOpsApp::on_viewport_touch(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (!app || !app->viewport_) return;
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;

    lv_point_t pt{};
    lv_indev_get_point(indev, &pt);
    lv_area_t coords{};
    lv_obj_get_coords(app->viewport_, &coords);
    app->handleViewportTouch(lv_event_get_code(event),
                             static_cast<int>(pt.x - coords.x1),
                             static_cast<int>(pt.y - coords.y1),
                             lv_tick_get());
}

void BubstalOpsApp::on_reconnect_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) app->net_.requestReconnect();
}

void BubstalOpsApp::on_devtools_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) app->openDevtoolsModal();
}

void BubstalOpsApp::on_devtools_clear_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (!app) return;
    app->devtools_cleared_count_ = app->last_devtools_total_;
    app->updateDevtoolsBadge(0);
    app->closeDevtoolsModal();
}

void BubstalOpsApp::on_devtools_close_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) app->closeDevtoolsModal();
}

void BubstalOpsApp::on_settings_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) app->openSettingsModal();
}

void BubstalOpsApp::on_settings_close_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) app->closeSettingsModal();
}

void BubstalOpsApp::on_settings_save_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) app->applySettingsFromModal();
}

void BubstalOpsApp::on_settings_proto_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (!app) return;
    app->draft_cfg_.use_delta_v1 = !app->draft_cfg_.use_delta_v1;
    app->refreshSettingsDraftLabels();
}

void BubstalOpsApp::on_settings_qual_delta_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (!app) return;
    auto *target = static_cast<lv_obj_t *>(lv_event_get_target(event));
    const int delta = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target)));
    const int q = std::clamp(static_cast<int>(app->draft_cfg_.quality) + delta, 20, 90);
    app->draft_cfg_.quality = static_cast<uint8_t>(q);
    app->refreshSettingsDraftLabels();
}

void BubstalOpsApp::on_settings_fps_delta_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (!app) return;
    auto *target = static_cast<lv_obj_t *>(lv_event_get_target(event));
    const int delta = static_cast<int>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(target)));
    const int f = std::clamp(static_cast<int>(app->draft_cfg_.fps) + delta, 1, 30);
    app->draft_cfg_.fps = static_cast<uint8_t>(f);
    app->refreshSettingsDraftLabels();
}

void BubstalOpsApp::on_settings_jwt_reveal_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (!app || !app->ta_jwt_ || !app->btn_jwt_reveal_) return;
    const bool masked = lv_textarea_get_password_mode(app->ta_jwt_);
    lv_textarea_set_password_mode(app->ta_jwt_, !masked);
    lv_obj_t *lbl = lv_obj_get_child(app->btn_jwt_reveal_, 0);
    if (lbl) {
        lv_label_set_text(lbl, masked ? "Hide" : "Show");
    }
}

void BubstalOpsApp::on_settings_selftest_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (!app) return;
    (void)app->runFullFrameTest();
    (void)app->runDeltaPatchTest();
}

void BubstalOpsApp::on_settings_ta_focused(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    auto *ta = static_cast<lv_obj_t *>(lv_event_get_target(event));
    if (app && app->settings_kb_ && ta) {
        lv_keyboard_set_textarea(app->settings_kb_, ta);
        lv_obj_clear_flag(app->settings_kb_, LV_OBJ_FLAG_HIDDEN);
    }
}

void BubstalOpsApp::on_settings_kb_event(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (!app || !app->settings_kb_) return;
    const lv_event_code_t code = lv_event_get_code(event);
    if (code == LV_EVENT_READY) {
        if (lv_keyboard_get_textarea(app->settings_kb_) == app->ta_url_ && app->ta_jwt_) {
            lv_keyboard_set_textarea(app->settings_kb_, app->ta_jwt_);
        } else {
            app->applySettingsFromModal();
        }
    } else if (code == LV_EVENT_CANCEL) {
        lv_obj_add_flag(app->settings_kb_, LV_OBJ_FLAG_HIDDEN);
    }
}

void BubstalOpsApp::on_take_over_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) {
        app->setTakeOver(!app->take_over_local_, true);
    }
}

void BubstalOpsApp::on_scroll_up_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) app->sendWheel(-kWheelStep);
}

void BubstalOpsApp::on_scroll_down_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) app->sendWheel(kWheelStep);
}

void BubstalOpsApp::on_tab_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) app->sendRemoteKey("Tab", "Tab", "");
}

void BubstalOpsApp::on_esc_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) app->sendRemoteKey("Escape", "Escape", "");
}

void BubstalOpsApp::on_keyframe_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) app->net_.requestKeyframe();
}

void BubstalOpsApp::on_numpad_btn_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (!app) return;
    auto *target = static_cast<lv_obj_t *>(lv_event_get_target(event));
    const uintptr_t idx = reinterpret_cast<uintptr_t>(lv_obj_get_user_data(target));
    if (idx < 12) {
        app->sendRemoteKey(kNumpadKeys[idx].key, kNumpadKeys[idx].code, kNumpadKeys[idx].text);
    }
}

bool BubstalOpsApp::onPause()
{
    if (take_over_local_) {
        setTakeOver(false, true);
    }
    net_.setPaused(true);
    return true;
}

bool BubstalOpsApp::onResume()
{
    net_.setPaused(false);
    return true;
}

bool BubstalOpsApp::onDestroy()
{
    if (ui_timer_) {
        lv_timer_del(ui_timer_);
        ui_timer_ = nullptr;
    }

    if (cursor_dot_) {
        lv_anim_del(cursor_dot_, anim_set_x_cb);
        lv_anim_del(cursor_dot_, anim_set_y_cb);
    }
    if (cursor_pill_) {
        lv_anim_del(cursor_pill_, anim_set_x_cb);
        lv_anim_del(cursor_pill_, anim_set_y_cb);
    }

    net_.stop();

    if (canvas_img_) {
        lv_obj_add_flag(canvas_img_, LV_OBJ_FLAG_HIDDEN);
        lv_img_set_src(canvas_img_, LV_SYMBOL_IMAGE);
    }
    lv_img_cache_invalidate_src(&canvas_dsc_);
    std::memset(&canvas_dsc_, 0, sizeof(canvas_dsc_));

    decoder_.deinit();

    if (root_) {
        lv_obj_del(root_);
        root_ = nullptr;
    }

    status_dot_ = hud_title_ = hud_metrics_ = nullptr;
    btn_devtools_ = devtools_badge_lbl_ = btn_settings_ = btn_reconnect_ = nullptr;
    viewport_ = canvas_img_ = cursor_dot_ = cursor_pill_ = cursor_label_ = nullptr;
    dock_ = btn_take_over_ = take_over_lbl_ = nullptr;
    btn_scroll_up_ = btn_scroll_dn_ = btn_key_tab_ = btn_key_esc_ = btn_keyframe_ = nullptr;
    info_label_ = mem_label_ = nullptr;
    for (auto &b : numpad_btns_) b = nullptr;
    devtools_modal_ = devtools_msg_lbl_ = nullptr;
    settings_modal_ = ta_url_ = ta_jwt_ = btn_jwt_reveal_ = btn_proto_ = nullptr;
    lbl_qual_val_ = lbl_fps_val_ = settings_err_lbl_ = settings_kb_ = nullptr;

    return true;
}
