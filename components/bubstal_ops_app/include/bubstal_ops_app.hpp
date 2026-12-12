/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once

#include <cstdint>

#include "bubstal_decoder.hpp"
#include "bubstal_net.hpp"
#include "crystal_app.hpp"

class BubstalOpsApp final : public CrystalApp {
public:
    BubstalOpsApp();

protected:
    bool onCreate() override;
    bool onPause() override;
    bool onResume() override;
    bool onDestroy() override;

private:
    bool runFullFrameTest();
    bool runDeltaPatchTest();
    void updateTestTelemetry(const char *stage, uint32_t decode_us, size_t jpeg_bytes);
    void pollStreamUi();

    void setTakeOver(bool active, bool send_ws = true);
    void sendWheel(int delta_y);
    void sendRemoteKey(const char *key, const char *code, const char *text);
    void handleViewportTouch(lv_event_code_t code, int vp_x, int vp_y, uint32_t now_ms);
    void updateCursorOverlay(const bubstal::BubstalTelemetry &tele, uint32_t now_ms);
    void hideCursorOverlay();

    void openDevtoolsModal();
    void closeDevtoolsModal();
    void openSettingsModal();
    void closeSettingsModal();
    void applySettingsFromModal();
    void refreshSettingsDraftLabels();
    void updateDevtoolsBadge(uint32_t visible_errors);

    static void on_ui_timer(lv_timer_t *timer);
    static void on_viewport_touch(lv_event_t *event);
    static void on_reconnect_clicked(lv_event_t *event);
    static void on_devtools_clicked(lv_event_t *event);
    static void on_devtools_clear_clicked(lv_event_t *event);
    static void on_devtools_close_clicked(lv_event_t *event);
    static void on_settings_clicked(lv_event_t *event);
    static void on_settings_close_clicked(lv_event_t *event);
    static void on_settings_save_clicked(lv_event_t *event);
    static void on_settings_proto_clicked(lv_event_t *event);
    static void on_settings_qual_delta_clicked(lv_event_t *event);
    static void on_settings_fps_delta_clicked(lv_event_t *event);
    static void on_settings_jwt_reveal_clicked(lv_event_t *event);
    static void on_settings_selftest_clicked(lv_event_t *event);
    static void on_settings_ta_focused(lv_event_t *event);
    static void on_settings_kb_event(lv_event_t *event);
    static void on_take_over_clicked(lv_event_t *event);
    static void on_scroll_up_clicked(lv_event_t *event);
    static void on_scroll_down_clicked(lv_event_t *event);
    static void on_tab_clicked(lv_event_t *event);
    static void on_esc_clicked(lv_event_t *event);
    static void on_keyframe_clicked(lv_event_t *event);
    static void on_numpad_btn_clicked(lv_event_t *event);

    bubstal::BubstalDecoder decoder_{};
    bubstal::BubstalNet net_{};
    bubstal::BubstalConfig cfg_{};
    bubstal::BubstalConfig draft_cfg_{};
    lv_img_dsc_t canvas_dsc_{};

    lv_obj_t *root_ = nullptr;
    lv_obj_t *status_dot_ = nullptr;
    lv_obj_t *hud_title_ = nullptr;
    lv_obj_t *hud_metrics_ = nullptr;
    lv_obj_t *btn_devtools_ = nullptr;
    lv_obj_t *devtools_badge_lbl_ = nullptr;
    lv_obj_t *btn_settings_ = nullptr;
    lv_obj_t *btn_reconnect_ = nullptr;

    lv_obj_t *viewport_ = nullptr;
    lv_obj_t *canvas_img_ = nullptr;
    lv_obj_t *cursor_dot_ = nullptr;
    lv_obj_t *cursor_pill_ = nullptr;
    lv_obj_t *cursor_label_ = nullptr;

    lv_obj_t *dock_ = nullptr;
    lv_obj_t *btn_take_over_ = nullptr;
    lv_obj_t *take_over_lbl_ = nullptr;
    lv_obj_t *btn_scroll_up_ = nullptr;
    lv_obj_t *btn_scroll_dn_ = nullptr;
    lv_obj_t *btn_key_tab_ = nullptr;
    lv_obj_t *btn_key_esc_ = nullptr;
    lv_obj_t *btn_keyframe_ = nullptr;
    lv_obj_t *info_label_ = nullptr;
    lv_obj_t *mem_label_ = nullptr;
    lv_obj_t *numpad_btns_[12]{};

    // DevTools popover modal
    lv_obj_t *devtools_modal_ = nullptr;
    lv_obj_t *devtools_msg_lbl_ = nullptr;
    uint32_t devtools_cleared_count_ = 0;
    uint32_t last_devtools_total_ = 0;
    char last_devtools_msg_[96]{};

    // Server / Proxy Settings modal
    lv_obj_t *settings_modal_ = nullptr;
    lv_obj_t *ta_url_ = nullptr;
    lv_obj_t *ta_jwt_ = nullptr;
    lv_obj_t *btn_jwt_reveal_ = nullptr;
    lv_obj_t *btn_proto_ = nullptr;
    lv_obj_t *lbl_qual_val_ = nullptr;
    lv_obj_t *lbl_fps_val_ = nullptr;
    lv_obj_t *settings_err_lbl_ = nullptr;
    lv_obj_t *settings_kb_ = nullptr;

    lv_timer_t *ui_timer_ = nullptr;

    uint32_t free_psram_before_ = 0;
    uint32_t free_sram_before_ = 0;
    uint32_t decode_count_ = 0;
    uint32_t last_telemetry_ms_ = 0;
    bool delta_applied_ = false;
    bool stream_has_frame_ = false;
    bool was_streaming_ = false;

    bool take_over_local_ = false;
    bool touch_down_ = false;
    uint32_t last_drag_ms_ = 0;
    int last_touch_rx_ = -1;
    int last_touch_ry_ = -1;

    uint32_t last_cursor_seq_ = 0;
    uint32_t last_cursor_seen_ms_ = 0;
    bool cursor_visible_ = false;
};
