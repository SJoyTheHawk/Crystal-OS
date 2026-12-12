/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "bubstal_decoder.hpp"
#include "bubstal_proto.hpp"
#include "crystal_app.hpp"

namespace bubstal {

struct BubstalConfig {
    char server_url[192]{};
    char jwt_token[512]{};
    bool use_delta_v1 = true;
    uint8_t quality = 45;
    uint8_t fps = 15;
};

struct BubstalTelemetry {
    NetState net_state = NetState::Idle;
    char status_detail[96]{};
    char route_name[16]{};
    char page_title[96]{};
    char page_url[160]{};

    bool take_over_active = false;
    bool browser_connected = false;
    uint32_t devtools_error_count = 0;
    char last_devtools_msg[96]{};

    bool has_cursor = false;
    int cursor_remote_x = 0;
    int cursor_remote_y = 0;
    char cursor_action[16]{};
    char cursor_label[48]{};
    uint32_t cursor_seq = 0;

    uint32_t full_frames = 0;
    uint32_t delta_frames = 0;
    uint32_t noop_frames = 0;
    uint32_t ack_sent = 0;
    uint32_t keyframe_reqs = 0;
    uint32_t last_decode_us = 0;
    uint32_t rx_kbps = 0;
    uint32_t fps_x10 = 0;
    uint32_t reconnect_count = 0;

    BubstalDecoder::DirtyBounds dirty{};
};

// Loads persisted settings from CrystalState NVS, seeding from Kconfig defaults if unset.
void load_config(CrystalState &state, BubstalConfig *out);
bool save_config(CrystalState &state, const BubstalConfig &cfg);
bool validate_config(const BubstalConfig &cfg, const char **out_error);

// Owns HTTP /stream-ticket acquisition, esp_websocket_client session, net_watchdog
// state machine (fresh ticket per reconnect), fragment reassembly, and Core 1 decode_task.
class BubstalNet {
public:
    BubstalNet() = default;
    ~BubstalNet();

    BubstalNet(const BubstalNet &) = delete;
    BubstalNet &operator=(const BubstalNet &) = delete;

    bool start(BubstalDecoder *decoder, const BubstalConfig &cfg);
    void stop();

    void setPaused(bool paused);
    void updateConfig(const BubstalConfig &cfg);
    void requestReconnect();
    void requestKeyframe();
    bool sendText(const char *json);

    // Thread-safe snapshot for the LVGL UI timer; clears accumulated DirtyBounds.
    void snapshotAndConsumeDirty(BubstalTelemetry *out);

    // Optional lock for running Phase 2 offline self-test buttons safely while stopped/idle.
    bool lockDecoder(uint32_t timeout_ms);
    void unlockDecoder();

#ifndef ESP_PLATFORM
    // Host unit-test inspection helpers (compiled out on ESP32-P4 firmware).
    void hostSetTelemetry(const BubstalTelemetry &tele);
    size_t hostSentCount() const;
    const char *hostSentAt(size_t index) const;
    void hostClearSent();
#endif

private:
    struct Impl;
    Impl *impl_ = nullptr;
};

} // namespace bubstal
