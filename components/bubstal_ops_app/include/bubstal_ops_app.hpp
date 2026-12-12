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
    void updateProtoButtonLabel();

    static void on_ui_timer(lv_timer_t *timer);
    static void on_redecode_clicked(lv_event_t *event);
    static void on_delta_clicked(lv_event_t *event);
    static void on_reconnect_clicked(lv_event_t *event);
    static void on_proto_clicked(lv_event_t *event);

    bubstal::BubstalDecoder decoder_{};
    bubstal::BubstalNet net_{};
    bubstal::BubstalConfig cfg_{};
    lv_img_dsc_t canvas_dsc_{};

    lv_obj_t *root_ = nullptr;
    lv_obj_t *status_dot_ = nullptr;
    lv_obj_t *hud_title_ = nullptr;
    lv_obj_t *hud_metrics_ = nullptr;
    lv_obj_t *canvas_img_ = nullptr;
    lv_obj_t *info_label_ = nullptr;
    lv_obj_t *mem_label_ = nullptr;
    lv_obj_t *btn_reconnect_ = nullptr;
    lv_obj_t *btn_proto_ = nullptr;
    lv_obj_t *btn_redecode_ = nullptr;
    lv_obj_t *btn_delta_ = nullptr;
    lv_timer_t *ui_timer_ = nullptr;

    uint32_t free_psram_before_ = 0;
    uint32_t free_sram_before_ = 0;
    uint32_t decode_count_ = 0;
    uint32_t last_telemetry_ms_ = 0;
    bool delta_applied_ = false;
    bool stream_has_frame_ = false;
};
