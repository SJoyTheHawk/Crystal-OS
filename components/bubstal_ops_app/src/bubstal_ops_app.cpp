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
constexpr uint16_t kPatchX = 560; // 16-aligned: 35 * 16
constexpr uint16_t kPatchY = 256; // 16-aligned: 16 * 16
constexpr uint16_t kPatchW = 128;
constexpr uint16_t kPatchH = 128;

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

lv_obj_t *make_action_btn(lv_obj_t *parent, const char *text, uint32_t bg_hex,
                          lv_event_cb_t cb, void *user)
{
    lv_obj_t *btn = lv_btn_create(parent);
    lv_obj_set_size(btn, 220, 46);
    lv_obj_set_style_bg_color(btn, lv_color_hex(bg_hex), 0);
    lv_obj_set_style_radius(btn, 10, 0);
    lv_obj_set_style_border_width(btn, 0, 0);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, user);

    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, text);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(0xf8fafc), 0);
    lv_obj_center(lbl);
    return btn;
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

    if (!decoder_.init(kStreamWidth, kStreamHeight)) {
#ifdef ESP_PLATFORM
        ESP_LOGE(TAG, "BubstalDecoder init failed");
#endif
        return false;
    }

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
    lv_obj_set_style_pad_hor(hud, 16, 0);
    lv_obj_set_style_pad_ver(hud, 0, 0);
    lv_obj_clear_flag(hud, LV_OBJ_FLAG_SCROLLABLE);

    status_dot_ = lv_obj_create(hud);
    lv_obj_set_size(status_dot_, 12, 12);
    lv_obj_set_style_radius(status_dot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(status_dot_, 0, 0);
    lv_obj_set_style_bg_color(status_dot_, lv_color_hex(0x34d399), 0);
    lv_obj_align(status_dot_, LV_ALIGN_LEFT_MID, 0, 0);

    hud_title_ = lv_label_create(hud);
    lv_label_set_text(hud_title_, "Bubstal Ops  |  Phase 2 HW JPEG");
    lv_obj_set_style_text_font(hud_title_, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(hud_title_, lv_color_hex(0xf1f5f9), 0);
    lv_obj_align(hud_title_, LV_ALIGN_LEFT_MID, 22, 0);

    hud_metrics_ = lv_label_create(hud);
    lv_label_set_text(hud_metrics_, "720x448 RGB565");
    lv_obj_set_style_text_font(hud_metrics_, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(hud_metrics_, lv_color_hex(0x38bdf8), 0);
    lv_obj_align(hud_metrics_, LV_ALIGN_RIGHT_MID, 0, 0);

    // 2. Stream Viewport (720 x 448)
    lv_obj_t *viewport = lv_obj_create(root_);
    lv_obj_set_pos(viewport, 0, kTopHudHeight);
    lv_obj_set_size(viewport, vis_w, kStreamHeight);
    lv_obj_set_style_bg_color(viewport, lv_color_black(), 0);
    lv_obj_set_style_border_width(viewport, 0, 0);
    lv_obj_set_style_radius(viewport, 0, 0);
    lv_obj_set_style_pad_all(viewport, 0, 0);
    lv_obj_clear_flag(viewport, LV_OBJ_FLAG_SCROLLABLE);

    std::memset(&canvas_dsc_, 0, sizeof(canvas_dsc_));
    canvas_dsc_.header.cf = LV_IMG_CF_TRUE_COLOR;
    canvas_dsc_.header.w = decoder_.width();
    canvas_dsc_.header.h = decoder_.height();
    canvas_dsc_.data_size = static_cast<uint32_t>(decoder_.canvas_bytes());
    canvas_dsc_.data = decoder_.canvas_fb();

    canvas_img_ = lv_img_create(viewport);
    lv_obj_set_pos(canvas_img_, 0, 0);
    lv_obj_set_size(canvas_img_, kStreamWidth, kStreamHeight);
    lv_img_set_src(canvas_img_, &canvas_dsc_);

    // 3. Bottom Control & Telemetry Dock (remaining height, ~184 px)
    const lv_coord_t dock_y = kTopHudHeight + kStreamHeight;
    const lv_coord_t dock_h = std::max<lv_coord_t>(120, vis_h - dock_y);
    lv_obj_t *dock = lv_obj_create(root_);
    lv_obj_set_pos(dock, 0, dock_y);
    lv_obj_set_size(dock, vis_w, dock_h);
    lv_obj_set_style_bg_color(dock, lv_color_hex(0x111827), 0);
    lv_obj_set_style_border_width(dock, 0, 0);
    lv_obj_set_style_radius(dock, 0, 0);
    lv_obj_set_style_pad_hor(dock, 20, 0);
    lv_obj_set_style_pad_ver(dock, 12, 0);
    lv_obj_clear_flag(dock, LV_OBJ_FLAG_SCROLLABLE);

    info_label_ = lv_label_create(dock);
    lv_obj_set_pos(info_label_, 0, 0);
    lv_obj_set_width(info_label_, vis_w - 40);
    lv_obj_set_style_text_font(info_label_, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(info_label_, lv_color_hex(0xe2e8f0), 0);
    lv_label_set_text(info_label_, "Initializing HW JPEG decode...");

    mem_label_ = lv_label_create(dock);
    lv_obj_set_pos(mem_label_, 0, 28);
    lv_obj_set_width(mem_label_, vis_w - 40);
    lv_obj_set_style_text_font(mem_label_, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(mem_label_, lv_color_hex(0x94a3b8), 0);
    lv_label_set_text(mem_label_, "Measuring SRAM / PSRAM...");

    btn_redecode_ = make_action_btn(dock, "Decode Full 720x448", 0x2563eb, on_redecode_clicked, this);
    lv_obj_align(btn_redecode_, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    btn_delta_ = make_action_btn(dock, "Blit 128x128 Delta", 0x059669, on_delta_clicked, this);
    lv_obj_align(btn_delta_, LV_ALIGN_BOTTOM_LEFT, 238, 0);

    if (!runFullFrameTest()) {
        lv_obj_set_style_bg_color(status_dot_, lv_color_hex(0xf87171), 0);
        lv_label_set_text(info_label_, "HW JPEG decode failed (check logs)");
    }

    return true;
}

bool BubstalOpsApp::runFullFrameTest()
{
    uint32_t decode_us = 0;
    const size_t len = test_frame_len();
    if (!decoder_.decode_and_blit_rect(0, 0, kStreamWidth, kStreamHeight,
                                       bubstal_test_frame_start, len, &decode_us)) {
        return false;
    }
    ++decode_count_;
    delta_applied_ = false;
    lv_img_cache_invalidate_src(&canvas_dsc_);
    lv_obj_invalidate(canvas_img_);
    updateTelemetry("FULL 720x448", decode_us, len);
    return true;
}

bool BubstalOpsApp::runDeltaPatchTest()
{
    uint32_t decode_us = 0;
    const size_t len = test_patch_len();
    if (!decoder_.decode_and_blit_rect(kPatchX, kPatchY, kPatchW, kPatchH,
                                       bubstal_test_patch_start, len, &decode_us)) {
        return false;
    }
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
    updateTelemetry("DELTA 128x128", decode_us, len);
    return true;
}

void BubstalOpsApp::updateTelemetry(const char *stage, uint32_t decode_us, size_t jpeg_bytes)
{
    uint32_t sram_now = 0;
    uint32_t psram_now = 0;
    query_memory(&sram_now, &psram_now);

    char hud_buf[64];
    std::snprintf(hud_buf, sizeof(hud_buf), "%.2f ms  (#%lu)",
                  static_cast<double>(decode_us) / 1000.0,
                  static_cast<unsigned long>(decode_count_));
    lv_label_set_text(hud_metrics_, hud_buf);

    char info_buf[160];
    std::snprintf(info_buf, sizeof(info_buf),
                  "%s OK: %zu B JPEG -> RGB565 in %lu us (%.2f ms) | Patch=%s",
                  stage, jpeg_bytes, static_cast<unsigned long>(decode_us),
                  static_cast<double>(decode_us) / 1000.0,
                  delta_applied_ ? "ON" : "OFF");
    lv_label_set_text(info_label_, info_buf);

    char mem_buf[160];
    std::snprintf(mem_buf, sizeof(mem_buf),
                  "SRAM free: %lu B (delta %ld B) | PSRAM free: %lu KB (delta %ld KB)",
                  static_cast<unsigned long>(sram_now),
                  static_cast<long>(sram_now) - static_cast<long>(free_sram_before_),
                  static_cast<unsigned long>(psram_now / 1024u),
                  (static_cast<long>(psram_now) - static_cast<long>(free_psram_before_)) / 1024L);
    lv_label_set_text(mem_label_, mem_buf);

#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "%s | %s", info_buf, mem_buf);
#endif
}

void BubstalOpsApp::on_redecode_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) {
        (void)app->runFullFrameTest();
    }
}

void BubstalOpsApp::on_delta_clicked(lv_event_t *event)
{
    auto *app = static_cast<BubstalOpsApp *>(lv_event_get_user_data(event));
    if (app) {
        (void)app->runDeltaPatchTest();
    }
}

bool BubstalOpsApp::onPause()
{
    return true;
}

bool BubstalOpsApp::onResume()
{
    return true;
}

bool BubstalOpsApp::onDestroy()
{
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
    status_dot_ = hud_title_ = hud_metrics_ = canvas_img_ = nullptr;
    info_label_ = mem_label_ = btn_redecode_ = btn_delta_ = nullptr;

    uint32_t sram_after = 0;
    uint32_t psram_after = 0;
    query_memory(&sram_after, &psram_after);
#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "onDestroy cleanup: SRAM free=%lu (before=%lu), PSRAM free=%lu (before=%lu)",
             static_cast<unsigned long>(sram_after),
             static_cast<unsigned long>(free_sram_before_),
             static_cast<unsigned long>(psram_after),
             static_cast<unsigned long>(free_psram_before_));
#endif
    return true;
}
