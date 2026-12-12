/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "bubstal_net.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

#ifdef ESP_PLATFORM
#include "cJSON.h"
#include "crystal_http.h"
#include "crystal_network.h"
#include "crystal_network_policy.hpp"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_websocket_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#endif

namespace bubstal {

namespace {

constexpr const char *kNvsKeyUrl = "srv_url";
constexpr const char *kNvsKeyJwt = "jwt_tok";
constexpr const char *kNvsKeyProto = "proto";
constexpr const char *kNvsKeyQuality = "quality";
constexpr const char *kNvsKeyFps = "fps";
#ifdef ESP_PLATFORM
constexpr const char *kNvsKeySeed = "seed_h";

uint32_t fnv1a_32(uint32_t h, const void *data, size_t len)
{
    const auto *p = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}
#endif

inline void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t n = 0;
    while (n + 1 < cap && src[n] != '\0') {
        dst[n] = src[n];
        ++n;
    }
    dst[n] = '\0';
}

uint8_t clamp_u8(uint32_t v, uint8_t lo, uint8_t hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return static_cast<uint8_t>(v);
}

#ifdef ESP_PLATFORM
constexpr const char *TAG = "bubstal_net";
constexpr size_t kRxSlotBytes = 160 * 1024;
constexpr size_t kTextRxBytes = 16 * 1024;
constexpr size_t kNumRxSlots = 3;
constexpr uint32_t kHttpOwnerId = 0x42554233u; // "BUB3"
constexpr uint32_t kTicketTimeoutMs = 6000;
constexpr uint32_t kWsConnectTimeoutMs = 10000;
constexpr int64_t kKeyframeReqMinIntervalUs = 500000;

void merge_dirty(BubstalDecoder::DirtyBounds *dst, const BubstalDecoder::DirtyBounds &src)
{
    if (!dst || !src.any) return;
    if (!dst->any) {
        *dst = src;
        return;
    }
    dst->x1 = std::min(dst->x1, src.x1);
    dst->y1 = std::min(dst->y1, src.y1);
    dst->x2 = std::max(dst->x2, src.x2);
    dst->y2 = std::max(dst->y2, src.y2);
}

const char *short_route_name(CrystalNetworkType type)
{
    switch (type) {
        case CrystalNetworkType::Ethernet: return "ETH";
        case CrystalNetworkType::WiFi: return "Wi-Fi";
        case CrystalNetworkType::None: return "Offline";
    }
    return "Offline";
}

struct JpegWireInfo {
    bool valid_soi = false;
    bool valid_eoi = false;
    uint8_t sof_marker = 0;
    uint16_t width = 0;
    uint16_t height = 0;
    uint8_t num_components = 0;
    uint8_t y_sampling = 0;
    bool has_sof = false;
};

JpegWireInfo inspect_jpeg_wire(const uint8_t *buf, size_t len)
{
    JpegWireInfo info{};
    if (!buf || len < 4) return info;
    info.valid_soi = (buf[0] == 0xFF && buf[1] == 0xD8);
    info.valid_eoi = (buf[len - 2] == 0xFF && buf[len - 1] == 0xD9);
    if (!info.valid_soi) return info;

    size_t pos = 2;
    while (pos + 1 < len) {
        if (buf[pos] != 0xFF) {
            ++pos;
            continue;
        }
        while (pos < len && buf[pos] == 0xFF) ++pos;
        if (pos >= len) break;
        const uint8_t marker = buf[pos++];
        if (marker == 0x00 || marker == 0xD8 || marker == 0xD9 || (marker >= 0xD0 && marker <= 0xD7)) {
            continue;
        }
        if (marker == 0xDA) { // SOS - entropy coded scan starts
            break;
        }
        if (pos + 2 > len) break;
        const uint16_t seg_len = static_cast<uint16_t>((buf[pos] << 8) | buf[pos + 1]);
        if (seg_len < 2 || pos + seg_len > len) break;
        if (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
            if (seg_len >= 8) {
                info.has_sof = true;
                info.sof_marker = marker;
                info.height = static_cast<uint16_t>((buf[pos + 3] << 8) | buf[pos + 4]);
                info.width = static_cast<uint16_t>((buf[pos + 5] << 8) | buf[pos + 6]);
                info.num_components = buf[pos + 7];
                if (seg_len >= 10) {
                    info.y_sampling = buf[pos + 9]; // (H << 4) | V
                }
            }
            break;
        }
        pos += seg_len;
    }
    return info;
}

const char *chroma_label(uint8_t num_comp, uint8_t y_samp)
{
    if (num_comp == 1) return "GRAY";
    if (num_comp != 3) return "UNK";
    if (y_samp == 0x22) return "4:2:0";
    if (y_samp == 0x21) return "4:2:2";
    if (y_samp == 0x11) return "4:4:4";
    return "OTHER";
}
#endif

} // namespace

void load_config(CrystalState &state, BubstalConfig *out)
{
    if (!out) return;
    *out = BubstalConfig{};

#ifdef ESP_PLATFORM
    copy_str(out->server_url, sizeof(out->server_url), CONFIG_BUBSTAL_DEFAULT_SERVER_URL);
    copy_str(out->jwt_token, sizeof(out->jwt_token), CONFIG_BUBSTAL_DEFAULT_JWT_TOKEN);
#ifdef CONFIG_BUBSTAL_USE_DELTA_V1
    out->use_delta_v1 = true;
#else
    out->use_delta_v1 = false;
#endif
    out->quality = clamp_u8(CONFIG_BUBSTAL_DEFAULT_QUALITY, 20, 90);
    out->fps = clamp_u8(CONFIG_BUBSTAL_DEFAULT_FPS, 1, 30);

    // Refresh stale NVS entries automatically when build-time Kconfig seed changes.
    uint32_t seed_h = 2166136261u;
    seed_h = fnv1a_32(seed_h, out->server_url, std::strlen(out->server_url));
    seed_h = fnv1a_32(seed_h, "|", 1);
    seed_h = fnv1a_32(seed_h, out->jwt_token, std::strlen(out->jwt_token));
    const uint8_t seed_flags[3] = {
        static_cast<uint8_t>(out->use_delta_v1 ? 1u : 0u),
        out->quality,
        out->fps,
    };
    seed_h = fnv1a_32(seed_h, seed_flags, sizeof(seed_flags));

    uint32_t stored_seed = 0;
    const bool has_seed = state.get_u32(kNvsKeySeed, &stored_seed);
    if (!has_seed || stored_seed != seed_h) {
        ESP_LOGI(TAG, "Kconfig seed updated (0x%08lx -> 0x%08lx); refreshing NVS defaults",
                 static_cast<unsigned long>(stored_seed), static_cast<unsigned long>(seed_h));
        (void)state.erase(kNvsKeyUrl);
        (void)state.erase(kNvsKeyJwt);
        (void)state.erase(kNvsKeyProto);
        (void)state.erase(kNvsKeyQuality);
        (void)state.erase(kNvsKeyFps);
        (void)state.set_u32(kNvsKeySeed, seed_h);
    }
#else
    out->use_delta_v1 = true;
    out->quality = 45;
    out->fps = 15;
#endif

    size_t len = sizeof(out->server_url);
    char buf[512];
    if (state.get(kNvsKeyUrl, buf, &len) && len > 0 && len < sizeof(out->server_url)) {
        buf[len] = '\0';
        copy_str(out->server_url, sizeof(out->server_url), buf);
    }

    len = sizeof(out->jwt_token);
    if (state.get(kNvsKeyJwt, buf, &len) && len > 0 && len < sizeof(out->jwt_token)) {
        buf[len] = '\0';
        copy_str(out->jwt_token, sizeof(out->jwt_token), buf);
    }

    uint32_t u32 = 0;
    if (state.get_u32(kNvsKeyProto, &u32)) {
        out->use_delta_v1 = (u32 == 0);
    }
    if (state.get_u32(kNvsKeyQuality, &u32)) {
        out->quality = clamp_u8(u32, 20, 90);
    }
    if (state.get_u32(kNvsKeyFps, &u32)) {
        out->fps = clamp_u8(u32, 1, 30);
    }

#ifdef ESP_PLATFORM
    ESP_LOGI(TAG, "Config loaded: url=%s jwt_len=%u proto=%s q=%u fps=%u",
             out->server_url,
             static_cast<unsigned>(std::strlen(out->jwt_token)),
             out->use_delta_v1 ? "delta_v1" : "raw_jpeg",
             static_cast<unsigned>(out->quality),
             static_cast<unsigned>(out->fps));
#endif
}

bool save_config(CrystalState &state, const BubstalConfig &cfg)
{
    bool ok = true;
    if (cfg.server_url[0] != '\0') {
        ok = ok && state.set(kNvsKeyUrl, cfg.server_url, std::strlen(cfg.server_url));
    } else {
        ok = ok && state.erase(kNvsKeyUrl);
    }
    if (cfg.jwt_token[0] != '\0') {
        ok = ok && state.set(kNvsKeyJwt, cfg.jwt_token, std::strlen(cfg.jwt_token));
    } else {
        ok = ok && state.erase(kNvsKeyJwt);
    }
    ok = ok && state.set_u32(kNvsKeyProto, cfg.use_delta_v1 ? 0u : 1u);
    ok = ok && state.set_u32(kNvsKeyQuality, clamp_u8(cfg.quality, 20, 90));
    ok = ok && state.set_u32(kNvsKeyFps, clamp_u8(cfg.fps, 1, 30));
    return ok;
}

bool validate_config(const BubstalConfig &cfg, const char **out_error)
{
    const char *err = nullptr;
    if (cfg.server_url[0] == '\0') {
        err = "Server URL not configured";
    } else {
        const StreamEndpoints ep = build_endpoints_from_base_url(
            cfg.server_url, "check", kCrystalP4StreamWidth, kCrystalP4StreamHeight,
            cfg.quality, cfg.fps, cfg.use_delta_v1 ? "delta_v1" : "raw_jpeg");
        if (!ep.valid) {
            if (ep.error && std::strcmp(ep.error, "loopback_disallowed_on_mcu") == 0) {
                err = "Loopback URL rejected (use LAN proxy IP)";
            } else if (ep.error && std::strcmp(ep.error, "unsupported_scheme") == 0) {
                err = "URL must start with http:// or https://";
            } else {
                err = ep.error ? ep.error : "Invalid server URL";
            }
        } else if (cfg.jwt_token[0] == '\0') {
            err = "JWT bearer token not configured";
        }
    }
    if (out_error) *out_error = err;
    return err == nullptr;
}

#ifndef ESP_PLATFORM

#include <string>
#include <vector>

struct BubstalNet::Impl {
    BubstalTelemetry telemetry{};
    BubstalConfig cfg{};
    std::vector<std::string> sent_messages{};
};

BubstalNet::~BubstalNet() { stop(); }

bool BubstalNet::start(BubstalDecoder *, const BubstalConfig &cfg)
{
    stop();
    impl_ = new Impl();
    impl_->cfg = cfg;
    const char *err = nullptr;
    if (!validate_config(cfg, &err)) {
        impl_->telemetry.net_state = NetState::ConfigError;
        copy_str(impl_->telemetry.status_detail, sizeof(impl_->telemetry.status_detail), err);
    } else {
        impl_->telemetry.net_state = NetState::Idle;
        copy_str(impl_->telemetry.status_detail, sizeof(impl_->telemetry.status_detail), "Host simulation");
    }
    copy_str(impl_->telemetry.route_name, sizeof(impl_->telemetry.route_name), "Host");
    return true;
}

void BubstalNet::stop()
{
    delete impl_;
    impl_ = nullptr;
}

void BubstalNet::setPaused(bool) {}
void BubstalNet::updateConfig(const BubstalConfig &cfg)
{
    if (!impl_) return;
    impl_->cfg = cfg;
    const char *err = nullptr;
    if (!validate_config(cfg, &err)) {
        impl_->telemetry.net_state = NetState::ConfigError;
        copy_str(impl_->telemetry.status_detail, sizeof(impl_->telemetry.status_detail), err);
    } else {
        impl_->telemetry.net_state = NetState::Idle;
        copy_str(impl_->telemetry.status_detail, sizeof(impl_->telemetry.status_detail), "Host simulation");
    }
}
void BubstalNet::requestReconnect()
{
    if (impl_) {
        ++impl_->telemetry.reconnect_count;
    }
}
void BubstalNet::requestKeyframe()
{
    if (impl_) {
        ++impl_->telemetry.keyframe_reqs;
        impl_->sent_messages.emplace_back("{\"type\":\"keyframe_req\",\"last_seq\":0}");
    }
}
bool BubstalNet::sendText(const char *json)
{
    if (!impl_ || !json || json[0] == '\0') return false;
    impl_->sent_messages.emplace_back(json);
    return true;
}
void BubstalNet::snapshotAndConsumeDirty(BubstalTelemetry *out)
{
    if (!out) return;
    if (!impl_) {
        *out = BubstalTelemetry{};
        return;
    }
    *out = impl_->telemetry;
    impl_->telemetry.dirty = BubstalDecoder::DirtyBounds{};
}
bool BubstalNet::lockDecoder(uint32_t) { return true; }
void BubstalNet::unlockDecoder() {}

void BubstalNet::hostSetTelemetry(const BubstalTelemetry &tele)
{
    if (impl_) {
        impl_->telemetry = tele;
    }
}

size_t BubstalNet::hostSentCount() const
{
    return impl_ ? impl_->sent_messages.size() : 0;
}

const char *BubstalNet::hostSentAt(size_t index) const
{
    if (!impl_ || index >= impl_->sent_messages.size()) return "";
    return impl_->sent_messages[index].c_str();
}

void BubstalNet::hostClearSent()
{
    if (impl_) {
        impl_->sent_messages.clear();
    }
}

#else // ESP_PLATFORM

struct BubstalNet::Impl {
    BubstalDecoder *decoder = nullptr;
    BubstalConfig cfg{};

    SemaphoreHandle_t state_mutex = nullptr;
    SemaphoreHandle_t tx_mutex = nullptr;
    SemaphoreHandle_t decoder_mutex = nullptr;
    SemaphoreHandle_t http_done_sem = nullptr;
    SemaphoreHandle_t net_done_sem = nullptr;
    SemaphoreHandle_t decode_done_sem = nullptr;

    TaskHandle_t net_task = nullptr;
    TaskHandle_t decode_task = nullptr;

    uint8_t *rx_slots[kNumRxSlots]{};
    uint8_t *text_rx_buf = nullptr;
    WsReassembler reassembler{};

    int active_rx_slot = 0;
    int pending_slot = -1;
    size_t pending_len = 0;
    int decoding_slot = -1;

    std::atomic<bool> stop_requested{false};
    std::atomic<bool> paused{false};
    std::atomic<bool> reconnect_requested{false};
    std::atomic<bool> keyframe_requested{false};
    std::atomic<bool> ws_connected{false};
    std::atomic<bool> ws_drop_event{false};

    esp_websocket_client_handle_t ws_client = nullptr;
    uint32_t ws_generation = 0;

    // Ticket HTTP request state
    uint32_t http_req_id = 0;
    bool http_ok = false;
    int http_status = 0;
    esp_err_t http_err = ESP_OK;
    char ticket_buf[160]{};
    char http_err_msg[64]{};

    // Delta sequence tracking (accessed by decode_task; reset on WS connect)
    uint32_t last_applied_seq = 0;
    bool has_full_frame = false;
    int64_t last_keyframe_req_us = 0;

    // Rate measurement window
    int64_t rate_window_start_us = 0;
    uint32_t window_bytes = 0;
    uint32_t window_frames = 0;

    // Wire inspection state (Stage 3A)
    uint32_t wire_text_count = 0;
    uint32_t wire_cursor_count = 0;
    uint32_t wire_bin_count = 0;
    uint16_t last_jpeg_w = 0;
    uint16_t last_jpeg_h = 0;
    uint8_t last_jpeg_sof = 0;
    uint8_t last_jpeg_samp = 0;
    bool logged_bad_binary = false;

    BubstalTelemetry telemetry{};

    void notify_net_watchdog();
    bool send_ws_text_locked(const char *json);
    void send_keyframe_req_throttled();
    void handle_text_message(const char *json, size_t len);
    void destroy_ws_client();

    static void ws_event_handler(void *arg, esp_event_base_t base, int32_t event_id, void *event_data);
    static void http_ticket_callback(const crystal_http_response_t *response, void *context);
    static void decode_task_fn(void *arg);
    static void net_watchdog_fn(void *arg);
};

void BubstalNet::Impl::notify_net_watchdog()
{
    if (net_task) {
        xTaskNotifyGive(net_task);
    }
}

bool BubstalNet::Impl::send_ws_text_locked(const char *json)
{
    if (!json || json[0] == '\0' || !tx_mutex) return false;
    if (xSemaphoreTake(tx_mutex, pdMS_TO_TICKS(100)) != pdTRUE) return false;
    bool ok = false;
    if (ws_client && ws_connected.load() &&
        esp_websocket_client_is_connected(ws_client)) {
        const int len = static_cast<int>(std::strlen(json));
        const int sent = esp_websocket_client_send_text(ws_client, json, len, pdMS_TO_TICKS(500));
        ok = (sent == len);
    }
    xSemaphoreGive(tx_mutex);
    return ok;
}

void BubstalNet::Impl::send_keyframe_req_throttled()
{
    const int64_t now = esp_timer_get_time();
    if (now - last_keyframe_req_us < kKeyframeReqMinIntervalUs) {
        return;
    }
    last_keyframe_req_us = now;
    char buf[96];
    if (format_keyframe_req_json(buf, sizeof(buf), last_applied_seq) > 0 &&
        send_ws_text_locked(buf)) {
        if (xSemaphoreTake(state_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            ++telemetry.keyframe_reqs;
            xSemaphoreGive(state_mutex);
        }
    }
}

void BubstalNet::Impl::handle_text_message(const char *json, size_t len)
{
    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!cJSON_IsObject(root)) {
        ESP_LOGW(TAG, "WS wire text (non-JSON, %u B): %.*s",
                 static_cast<unsigned>(len), static_cast<int>(std::min<size_t>(len, 192)), json ? json : "");
        cJSON_Delete(root);
        return;
    }
    const cJSON *type_item = cJSON_GetObjectItemCaseSensitive(root, "type");
    const char *type = cJSON_IsString(type_item) ? type_item->valuestring : nullptr;
    ++wire_text_count;
    if (!type) {
        ESP_LOGW(TAG, "WS wire text (no type, %u B): %.*s",
                 static_cast<unsigned>(len), static_cast<int>(std::min<size_t>(len, 192)), json);
        cJSON_Delete(root);
        return;
    }

    if (std::strcmp(type, "cursor") == 0) {
        ++wire_cursor_count;
        if (wire_cursor_count <= 3 || (wire_cursor_count % 50) == 0) {
            ESP_LOGI(TAG, "WS wire text #%lu [cursor #%lu] (%u B): %.*s",
                     static_cast<unsigned long>(wire_text_count),
                     static_cast<unsigned long>(wire_cursor_count),
                     static_cast<unsigned>(len), static_cast<int>(std::min<size_t>(len, 192)), json);
        }
    } else {
        ESP_LOGI(TAG, "WS wire text #%lu [%s] (%u B): %.*s",
                 static_cast<unsigned long>(wire_text_count), type,
                 static_cast<unsigned>(len), static_cast<int>(std::min<size_t>(len, 256)), json);
    }

    if (xSemaphoreTake(state_mutex, pdMS_TO_TICKS(30)) == pdTRUE) {
        if (std::strcmp(type, "cursor") == 0) {
            const cJSON *x = cJSON_GetObjectItemCaseSensitive(root, "x");
            const cJSON *y = cJSON_GetObjectItemCaseSensitive(root, "y");
            const cJSON *act = cJSON_GetObjectItemCaseSensitive(root, "action");
            const cJSON *lbl = cJSON_GetObjectItemCaseSensitive(root, "label");
            if (cJSON_IsNumber(x) && cJSON_IsNumber(y)) {
                telemetry.has_cursor = true;
                telemetry.cursor_remote_x = x->valueint;
                telemetry.cursor_remote_y = y->valueint;
                copy_str(telemetry.cursor_action, sizeof(telemetry.cursor_action),
                         cJSON_IsString(act) ? act->valuestring : "move");
                copy_str(telemetry.cursor_label, sizeof(telemetry.cursor_label),
                         cJSON_IsString(lbl) ? lbl->valuestring : "");
                ++telemetry.cursor_seq;
            }
        } else if (std::strcmp(type, "status") == 0 || std::strcmp(type, "browser_state") == 0 ||
                   std::strcmp(type, "meta") == 0) {
            const cJSON *title = cJSON_GetObjectItemCaseSensitive(root, "title");
            const cJSON *url = cJSON_GetObjectItemCaseSensitive(root, "url");
            const cJSON *conn = cJSON_GetObjectItemCaseSensitive(root, "connected");
            const bool url_changed =
                cJSON_IsString(url) && url->valuestring[0] != '\0' &&
                std::strcmp(telemetry.page_url, url->valuestring) != 0;
            if (cJSON_IsString(url) && url->valuestring[0] != '\0') {
                copy_str(telemetry.page_url, sizeof(telemetry.page_url), url->valuestring);
            }
            if (cJSON_IsString(title) && title->valuestring[0] != '\0') {
                copy_str(telemetry.page_title, sizeof(telemetry.page_title), title->valuestring);
            } else if (url_changed) {
                telemetry.page_title[0] = '\0';
            }
            if (cJSON_IsBool(conn)) {
                telemetry.browser_connected = cJSON_IsTrue(conn);
            }
        } else if (std::strcmp(type, "take_over") == 0) {
            const cJSON *active = cJSON_GetObjectItemCaseSensitive(root, "active");
            if (cJSON_IsBool(active)) {
                telemetry.take_over_active = cJSON_IsTrue(active);
            }
        } else if (std::strcmp(type, "devtools") == 0 || std::strcmp(type, "devtools_error") == 0) {
            const cJSON *lvl = cJSON_GetObjectItemCaseSensitive(root, "level");
            const bool is_err = !cJSON_IsString(lvl) || std::strcmp(lvl->valuestring, "error") == 0;
            if (is_err) {
                ++telemetry.devtools_error_count;
                const cJSON *txt = cJSON_GetObjectItemCaseSensitive(root, "text");
                if (!cJSON_IsString(txt)) {
                    txt = cJSON_GetObjectItemCaseSensitive(root, "message");
                }
                if (cJSON_IsString(txt)) {
                    copy_str(telemetry.last_devtools_msg, sizeof(telemetry.last_devtools_msg), txt->valuestring);
                }
            }
        } else if (std::strcmp(type, "error") == 0) {
            const cJSON *msg = cJSON_GetObjectItemCaseSensitive(root, "message");
            if (cJSON_IsString(msg)) {
                copy_str(telemetry.status_detail, sizeof(telemetry.status_detail), msg->valuestring);
            }
        }
        xSemaphoreGive(state_mutex);
    }
    cJSON_Delete(root);
}

void BubstalNet::Impl::ws_event_handler(void *arg, esp_event_base_t, int32_t event_id, void *event_data)
{
    auto *impl = static_cast<BubstalNet::Impl *>(arg);
    if (!impl || impl->stop_requested.load()) return;

    const auto *data = static_cast<const esp_websocket_event_data_t *>(event_data);
    switch (event_id) {
        case WEBSOCKET_EVENT_CONNECTED: {
            ESP_LOGI(TAG, "WebSocket connected");
            impl->ws_connected.store(true);
            impl->ws_drop_event.store(false);
            impl->reassembler.reset();
            if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                impl->telemetry.net_state = NetState::Streaming;
                copy_str(impl->telemetry.status_detail, sizeof(impl->telemetry.status_detail), "Streaming");
                xSemaphoreGive(impl->state_mutex);
            }
            impl->notify_net_watchdog();
            break;
        }
        case WEBSOCKET_EVENT_DISCONNECTED:
        case WEBSOCKET_EVENT_CLOSED: {
            const int close_code = data ? data->close_status_code : 0;
            ESP_LOGW(TAG, "WebSocket disconnected (event=%ld close_code=%d)",
                     static_cast<long>(event_id), close_code);
            impl->ws_connected.store(false);
            impl->ws_drop_event.store(true);
            impl->reassembler.reset();
            if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                impl->telemetry.take_over_active = false;
                impl->telemetry.has_cursor = false;
                impl->telemetry.browser_connected = false;
                if (close_code == 4401) {
                    copy_str(impl->telemetry.status_detail, sizeof(impl->telemetry.status_detail),
                             "Ticket rejected (4401)");
                } else if (close_code != 0) {
                    std::snprintf(impl->telemetry.status_detail, sizeof(impl->telemetry.status_detail),
                                  "WS closed (%d)", close_code);
                } else if (impl->telemetry.net_state == NetState::Streaming) {
                    copy_str(impl->telemetry.status_detail, sizeof(impl->telemetry.status_detail),
                             "WS disconnected");
                }
                xSemaphoreGive(impl->state_mutex);
            }
            impl->notify_net_watchdog();
            break;
        }
        case WEBSOCKET_EVENT_ERROR: {
            impl->ws_connected.store(false);
            impl->ws_drop_event.store(true);
            if (data) {
                ESP_LOGW(TAG, "WebSocket error type=%d http=%d sock_errno=%d tls=%s",
                         static_cast<int>(data->error_handle.error_type),
                         data->error_handle.esp_ws_handshake_status_code,
                         data->error_handle.esp_transport_sock_errno,
                         esp_err_to_name(data->error_handle.esp_tls_last_esp_err));
                if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
                    impl->telemetry.take_over_active = false;
                    impl->telemetry.has_cursor = false;
                    impl->telemetry.browser_connected = false;
                    if (data->error_handle.error_type == WEBSOCKET_ERROR_TYPE_HANDSHAKE &&
                        data->error_handle.esp_ws_handshake_status_code != 0) {
                        std::snprintf(impl->telemetry.status_detail, sizeof(impl->telemetry.status_detail),
                                      "WS handshake HTTP %d",
                                      data->error_handle.esp_ws_handshake_status_code);
                    } else if (data->error_handle.error_type == WEBSOCKET_ERROR_TYPE_PONG_TIMEOUT) {
                        copy_str(impl->telemetry.status_detail, sizeof(impl->telemetry.status_detail),
                                 "WS ping timeout");
                    } else {
                        copy_str(impl->telemetry.status_detail, sizeof(impl->telemetry.status_detail),
                                 "WS transport error");
                    }
                    xSemaphoreGive(impl->state_mutex);
                }
            }
            impl->notify_net_watchdog();
            break;
        }
        case WEBSOCKET_EVENT_DATA: {
            if (!data) break;
            const auto res = impl->reassembler.feed(
                data->op_code, data->fin, data->payload_len, data->payload_offset,
                reinterpret_cast<const uint8_t *>(data->data_ptr), data->data_len);
            if (res.status == WsReassembler::Status::ReadyText) {
                impl->handle_text_message(reinterpret_cast<const char *>(res.data), res.len);
            } else if (res.status == WsReassembler::Status::ReadyBinary) {
                if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
                    impl->window_bytes += static_cast<uint32_t>(res.len);
                    const int completed_slot = impl->active_rx_slot;
                    impl->pending_slot = completed_slot;
                    impl->pending_len = res.len;
                    int next_slot = -1;
                    for (int i = 0; i < static_cast<int>(kNumRxSlots); ++i) {
                        if (i != impl->decoding_slot && i != impl->pending_slot) {
                            next_slot = i;
                            break;
                        }
                    }
                    if (next_slot >= 0) {
                        impl->active_rx_slot = next_slot;
                        impl->reassembler.set_binary_buffer(impl->rx_slots[next_slot], kRxSlotBytes);
                    }
                    xSemaphoreGive(impl->state_mutex);
                    if (impl->decode_task) {
                        xTaskNotifyGive(impl->decode_task);
                    }
                }
            } else if (res.status == WsReassembler::Status::Overflow) {
                ESP_LOGW(TAG, "WS frame exceeded %u B RX slot; requesting keyframe",
                         static_cast<unsigned>(kRxSlotBytes));
                impl->keyframe_requested.store(true);
                if (impl->decode_task) {
                    xTaskNotifyGive(impl->decode_task);
                }
            }
            break;
        }
        default:
            break;
    }
}

void BubstalNet::Impl::http_ticket_callback(const crystal_http_response_t *response, void *context)
{
    auto *impl = static_cast<BubstalNet::Impl *>(context);
    if (!impl) {
        crystal_http_response_release(response);
        return;
    }

    bool ok = false;
    char ticket[160]{};
    char err_msg[64]{};
    const int status = response ? response->status_code : 0;
    const esp_err_t terr = response ? response->transport_error : ESP_FAIL;

    if (response && terr == ESP_OK && status == 200 && response->body && response->body_len > 0) {
        const size_t body_len = response->body_len;
        const char *body_str = reinterpret_cast<const char *>(response->body);
        cJSON *root = cJSON_ParseWithLength(body_str, body_len);
        const cJSON *t = cJSON_IsObject(root) ? cJSON_GetObjectItemCaseSensitive(root, "ticket") : nullptr;
        const cJSON *exp = cJSON_IsObject(root) ? cJSON_GetObjectItemCaseSensitive(root, "expires_in") : nullptr;
        if (cJSON_IsString(t) && t->valuestring && t->valuestring[0] != '\0' &&
            std::strlen(t->valuestring) < sizeof(ticket)) {
            copy_str(ticket, sizeof(ticket), t->valuestring);
            ok = true;
            ESP_LOGI(TAG, "Ticket HTTP 200 (%u B): ticket_len=%u prefix=%.8s... expires_in=%d",
                     static_cast<unsigned>(body_len),
                     static_cast<unsigned>(std::strlen(ticket)),
                     ticket,
                     cJSON_IsNumber(exp) ? exp->valueint : -1);
            // Log full keys/structure once with ticket redacted for schema verification
            for (const cJSON *child = root->child; child != nullptr; child = child->next) {
                if (child->string && std::strcmp(child->string, "ticket") != 0) {
                    char *val_str = cJSON_PrintUnformatted(child);
                    ESP_LOGI(TAG, "  ticket JSON field: %s=%s", child->string, val_str ? val_str : "?");
                    if (val_str) cJSON_free(val_str);
                }
            }
        } else {
            ESP_LOGW(TAG, "Ticket HTTP 200 invalid JSON (%u B): %.*s",
                     static_cast<unsigned>(body_len),
                     static_cast<int>(std::min<size_t>(body_len, 192)), body_str);
            copy_str(err_msg, sizeof(err_msg), "Ticket JSON invalid");
        }
        cJSON_Delete(root);
    } else if (terr != ESP_OK) {
        ESP_LOGW(TAG, "Ticket transport error: %s", esp_err_to_name(terr));
        std::snprintf(err_msg, sizeof(err_msg), "Ticket %s", esp_err_to_name(terr));
    } else {
        const size_t body_len = (response && response->body) ? response->body_len : 0;
        ESP_LOGW(TAG, "Ticket HTTP %d (%u B): %.*s", status, static_cast<unsigned>(body_len),
                 static_cast<int>(std::min<size_t>(body_len, 192)),
                 (response && response->body) ? reinterpret_cast<const char *>(response->body) : "");
        std::snprintf(err_msg, sizeof(err_msg), "Ticket HTTP %d", status);
    }

    crystal_http_response_release(response);

    if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        impl->http_ok = ok;
        impl->http_status = status;
        impl->http_err = terr;
        copy_str(impl->ticket_buf, sizeof(impl->ticket_buf), ticket);
        copy_str(impl->http_err_msg, sizeof(impl->http_err_msg), err_msg);
        xSemaphoreGive(impl->state_mutex);
    }
    if (impl->http_done_sem) {
        xSemaphoreGive(impl->http_done_sem);
    }
}

void BubstalNet::Impl::destroy_ws_client()
{
    esp_websocket_client_handle_t client = nullptr;
    if (tx_mutex && xSemaphoreTake(tx_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
        client = ws_client;
        ws_client = nullptr;
        ws_connected.store(false);
        xSemaphoreGive(tx_mutex);
    } else {
        client = ws_client;
        ws_client = nullptr;
        ws_connected.store(false);
    }
    if (client) {
        esp_websocket_client_stop(client);
        esp_websocket_client_destroy(client);
    }
    if (state_mutex && xSemaphoreTake(state_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        telemetry.take_over_active = false;
        telemetry.has_cursor = false;
        telemetry.browser_connected = false;
        xSemaphoreGive(state_mutex);
    }
}

void BubstalNet::Impl::decode_task_fn(void *arg)
{
    auto *impl = static_cast<BubstalNet::Impl *>(arg);
    ESP_LOGI(TAG, "decode_task started on core %d", xPortGetCoreID());

    while (!impl->stop_requested.load()) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        if (impl->stop_requested.load()) break;

        if (impl->keyframe_requested.exchange(false)) {
            impl->has_full_frame = false;
            impl->send_keyframe_req_throttled();
        }

        while (!impl->stop_requested.load()) {
            int slot_idx = -1;
            size_t pkt_len = 0;
            bool use_delta = true;

            if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
                if (impl->pending_slot >= 0) {
                    slot_idx = impl->pending_slot;
                    pkt_len = impl->pending_len;
                    impl->pending_slot = -1;
                    impl->pending_len = 0;
                    impl->decoding_slot = slot_idx;
                }
                use_delta = impl->cfg.use_delta_v1;
                xSemaphoreGive(impl->state_mutex);
            }

            if (slot_idx < 0) {
                // Keep 1-second rate telemetry accurate (decays to 0 during idle).
                if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
                    const int64_t now_us = esp_timer_get_time();
                    if (impl->rate_window_start_us == 0) {
                        impl->rate_window_start_us = now_us;
                    } else if (now_us - impl->rate_window_start_us >= 1000000) {
                        const int64_t elapsed_ms = (now_us - impl->rate_window_start_us) / 1000;
                        if (elapsed_ms > 0) {
                            impl->telemetry.rx_kbps = static_cast<uint32_t>(
                                (static_cast<uint64_t>(impl->window_bytes) * 1000ULL) /
                                (static_cast<uint64_t>(elapsed_ms) * 1024ULL));
                            impl->telemetry.fps_x10 = static_cast<uint32_t>(
                                (static_cast<uint64_t>(impl->window_frames) * 10000ULL) /
                                static_cast<uint64_t>(elapsed_ms));
                        }
                        impl->rate_window_start_us = now_us;
                        impl->window_bytes = 0;
                        impl->window_frames = 0;
                    }
                    xSemaphoreGive(impl->state_mutex);
                }
                break;
            }

            const uint8_t *buf = impl->rx_slots[slot_idx];
            bool frame_rendered = false;
            bool is_full = false;
            bool is_delta = false;
            bool is_noop = false;
            uint32_t decode_us = 0;
            BubstalDecoder::DirtyBounds dirty{};

            if (use_delta) {
                DeltaPacketView pkt{};
                const ParseStatus ps = parse_delta_v1(
                    buf, pkt_len, impl->decoder->width(), impl->decoder->height(), &pkt);
                if (ps == ParseStatus::Ok) {
                    if (pkt.frame_type == FrameType::NoopSync) {
                        is_noop = true;
                    } else if (validate_delta_sequence(impl->last_applied_seq, impl->has_full_frame, pkt)) {
                        if (xSemaphoreTake(impl->decoder_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
                            const bool applied = impl->decoder->apply_packet(pkt, &dirty, &decode_us);
                            xSemaphoreGive(impl->decoder_mutex);
                            if (applied) {
                                impl->last_applied_seq = pkt.seq;
                                impl->has_full_frame = true;
                                frame_rendered = true;
                                is_full = (pkt.frame_type == FrameType::Full);
                                is_delta = (pkt.frame_type == FrameType::DeltaRects);
                                char ack_buf[64];
                                if (format_ack_json(ack_buf, sizeof(ack_buf), pkt.seq) > 0 &&
                                    impl->send_ws_text_locked(ack_buf)) {
                                    if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
                                        ++impl->telemetry.ack_sent;
                                        xSemaphoreGive(impl->state_mutex);
                                    }
                                }
                            } else {
                                ESP_LOGW(TAG, "HW decode failed for seq=%lu",
                                         static_cast<unsigned long>(pkt.seq));
                                impl->has_full_frame = false;
                                impl->send_keyframe_req_throttled();
                            }
                        }
                    } else {
                        ESP_LOGW(TAG, "Delta seq mismatch: base=%lu expected=%lu has_full=%d",
                                 static_cast<unsigned long>(pkt.base_seq),
                                 static_cast<unsigned long>(impl->last_applied_seq),
                                 impl->has_full_frame ? 1 : 0);
                        impl->send_keyframe_req_throttled();
                    }
                } else {
                    ESP_LOGW(TAG, "delta_v1 parse error: %s (len=%u)",
                             parse_status_name(ps), static_cast<unsigned>(pkt_len));
                    impl->send_keyframe_req_throttled();
                }
            } else {
                ++impl->wire_bin_count;
                const JpegWireInfo jinfo = inspect_jpeg_wire(buf, pkt_len);
                if (!jinfo.valid_soi) {
                    if (!impl->logged_bad_binary) {
                        impl->logged_bad_binary = true;
                        ESP_LOGW(TAG, "WS wire raw_jpeg #%lu non-JPEG binary (%u B): %02x %02x %02x %02x %02x %02x %02x %02x",
                                 static_cast<unsigned long>(impl->wire_bin_count),
                                 static_cast<unsigned>(pkt_len),
                                 pkt_len > 0 ? buf[0] : 0, pkt_len > 1 ? buf[1] : 0,
                                 pkt_len > 2 ? buf[2] : 0, pkt_len > 3 ? buf[3] : 0,
                                 pkt_len > 4 ? buf[4] : 0, pkt_len > 5 ? buf[5] : 0,
                                 pkt_len > 6 ? buf[6] : 0, pkt_len > 7 ? buf[7] : 0);
                    }
                } else {
                    if (impl->wire_bin_count == 1 ||
                        jinfo.width != impl->last_jpeg_w ||
                        jinfo.height != impl->last_jpeg_h ||
                        jinfo.sof_marker != impl->last_jpeg_sof ||
                        jinfo.y_sampling != impl->last_jpeg_samp) {
                        impl->last_jpeg_w = jinfo.width;
                        impl->last_jpeg_h = jinfo.height;
                        impl->last_jpeg_sof = jinfo.sof_marker;
                        impl->last_jpeg_samp = jinfo.y_sampling;
                        ESP_LOGI(TAG,
                                 "WS wire raw_jpeg #%lu: %u B, SOF=0x%02X (%ux%u), comp=%u %s (0x%02X), EOI=%s",
                                 static_cast<unsigned long>(impl->wire_bin_count),
                                 static_cast<unsigned>(pkt_len),
                                 static_cast<unsigned>(jinfo.sof_marker),
                                 static_cast<unsigned>(jinfo.width),
                                 static_cast<unsigned>(jinfo.height),
                                 static_cast<unsigned>(jinfo.num_components),
                                 chroma_label(jinfo.num_components, jinfo.y_sampling),
                                 static_cast<unsigned>(jinfo.y_sampling),
                                 jinfo.valid_eoi ? "OK" : "MISSING");
                    }
                    if (xSemaphoreTake(impl->decoder_mutex, pdMS_TO_TICKS(200)) == pdTRUE) {
                        const uint16_t w = impl->decoder->width();
                        const uint16_t h = impl->decoder->height();
                        const bool ok = impl->decoder->decode_and_blit_rect(0, 0, w, h, buf, pkt_len, &decode_us);
                        xSemaphoreGive(impl->decoder_mutex);
                        if (ok) {
                            dirty.any = true;
                            dirty.x1 = 0;
                            dirty.y1 = 0;
                            dirty.x2 = static_cast<uint16_t>(w - 1);
                            dirty.y2 = static_cast<uint16_t>(h - 1);
                            frame_rendered = true;
                            is_full = true;
                        }
                    }
                }
            }

            if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
                impl->decoding_slot = -1;
                if (is_noop) {
                    ++impl->telemetry.noop_frames;
                }
                if (frame_rendered) {
                    if (is_full) ++impl->telemetry.full_frames;
                    if (is_delta) ++impl->telemetry.delta_frames;
                    impl->telemetry.last_decode_us = decode_us;
                    merge_dirty(&impl->telemetry.dirty, dirty);
                    ++impl->window_frames;
                }
                const int64_t now_us = esp_timer_get_time();
                if (impl->rate_window_start_us == 0) {
                    impl->rate_window_start_us = now_us;
                } else if (now_us - impl->rate_window_start_us >= 1000000) {
                    const int64_t elapsed_ms = (now_us - impl->rate_window_start_us) / 1000;
                    if (elapsed_ms > 0) {
                        impl->telemetry.rx_kbps = static_cast<uint32_t>(
                            (static_cast<uint64_t>(impl->window_bytes) * 1000ULL) /
                            (static_cast<uint64_t>(elapsed_ms) * 1024ULL));
                        impl->telemetry.fps_x10 = static_cast<uint32_t>(
                            (static_cast<uint64_t>(impl->window_frames) * 10000ULL) /
                            static_cast<uint64_t>(elapsed_ms));
                    }
                    impl->rate_window_start_us = now_us;
                    impl->window_bytes = 0;
                    impl->window_frames = 0;
                }
                xSemaphoreGive(impl->state_mutex);
            }
        }
    }

    ESP_LOGI(TAG, "decode_task exiting");
    if (impl->decode_done_sem) {
        xSemaphoreGive(impl->decode_done_sem);
    }
    vTaskDelete(NULL);
}

void BubstalNet::Impl::net_watchdog_fn(void *arg)
{
    auto *impl = static_cast<BubstalNet::Impl *>(arg);
    ESP_LOGI(TAG, "net_watchdog started on core %d", xPortGetCoreID());

    uint32_t last_net_rev = crystal_network_revision();
    uint32_t backoff_ms = 0;
    int64_t backoff_until_us = 0;
    int64_t ws_connect_start_us = 0;
    int64_t last_stats_log_us = 0;

    auto set_state = [&](NetState st, const char *detail) {
        if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            impl->telemetry.net_state = st;
            if (detail) {
                copy_str(impl->telemetry.status_detail, sizeof(impl->telemetry.status_detail), detail);
            }
            copy_str(impl->telemetry.route_name, sizeof(impl->telemetry.route_name),
                     short_route_name(crystal_network_active_type()));
            xSemaphoreGive(impl->state_mutex);
        }
    };

    while (!impl->stop_requested.load()) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
        if (impl->stop_requested.load()) break;

        if (impl->paused.load()) {
            impl->destroy_ws_client();
            set_state(NetState::Idle, "Paused");
            continue;
        }

        // Snapshot current config & route revision
        BubstalConfig cfg{};
        if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            cfg = impl->cfg;
            copy_str(impl->telemetry.route_name, sizeof(impl->telemetry.route_name),
                     short_route_name(crystal_network_active_type()));
            xSemaphoreGive(impl->state_mutex);
        }

        const char *cfg_err = nullptr;
        if (!validate_config(cfg, &cfg_err)) {
            impl->destroy_ws_client();
            backoff_ms = 0;
            set_state(NetState::ConfigError, cfg_err);
            continue;
        }

        const uint32_t net_rev = crystal_network_revision();
        const bool has_ip = crystal_network_has_ip();

        if (!has_ip) {
            if (impl->ws_client) {
                ESP_LOGW(TAG, "Network IP lost; closing WebSocket");
                impl->destroy_ws_client();
            }
            last_net_rev = net_rev;
            backoff_ms = 0;
            set_state(NetState::NetDown, "Waiting for network IP");
            continue;
        }

        // Route switchover (Ethernet <-> Wi-Fi or DHCP lease renewal): recycle WS immediately
        if (net_rev != last_net_rev) {
            ESP_LOGI(TAG, "Network route revision changed (%lu -> %lu); reconnecting immediately",
                     static_cast<unsigned long>(last_net_rev), static_cast<unsigned long>(net_rev));
            last_net_rev = net_rev;
            impl->destroy_ws_client();
            backoff_ms = 0;
            backoff_until_us = 0;
            impl->reconnect_requested.store(true);
        }

        if (impl->reconnect_requested.exchange(false)) {
            impl->destroy_ws_client();
            backoff_ms = 0;
            backoff_until_us = 0;
        }

        // Handle active WS session monitoring / teardown on drop
        if (impl->ws_client) {
            if (impl->ws_drop_event.exchange(false)) {
                impl->destroy_ws_client();
                backoff_ms = next_backoff_ms(backoff_ms);
                backoff_until_us = esp_timer_get_time() + static_cast<int64_t>(backoff_ms) * 1000LL;
                if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
                    ++impl->telemetry.reconnect_count;
                    impl->telemetry.net_state = NetState::BackoffWait;
                    xSemaphoreGive(impl->state_mutex);
                }
                continue;
            }
            if (!impl->ws_connected.load() &&
                (esp_timer_get_time() - ws_connect_start_us) > static_cast<int64_t>(kWsConnectTimeoutMs) * 1000LL) {
                ESP_LOGW(TAG, "WebSocket handshake timeout; retrying with fresh ticket");
                impl->destroy_ws_client();
                backoff_ms = next_backoff_ms(backoff_ms);
                backoff_until_us = esp_timer_get_time() + static_cast<int64_t>(backoff_ms) * 1000LL;
                set_state(NetState::BackoffWait, "WS connect timeout");
                continue;
            }
            if (impl->ws_connected.load()) {
                backoff_ms = 0;
                const int64_t now_log_us = esp_timer_get_time();
                if (now_log_us - last_stats_log_us >= 5000000LL) {
                    last_stats_log_us = now_log_us;
                    BubstalTelemetry snap{};
                    if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
                        snap = impl->telemetry;
                        xSemaphoreGive(impl->state_mutex);
                    }
                    ESP_LOGI(TAG,
                             "Stream stats proto=%s FULL=%lu DELTA=%lu NOOP=%lu ack=%lu fps=%.1f kbps=%lu dec=%luus KFreq=%lu reconn=%lu sram=%lu psram=%luKB",
                             cfg.use_delta_v1 ? "delta_v1" : "raw_jpeg",
                             static_cast<unsigned long>(snap.full_frames),
                             static_cast<unsigned long>(snap.delta_frames),
                             static_cast<unsigned long>(snap.noop_frames),
                             static_cast<unsigned long>(snap.ack_sent),
                             static_cast<double>(snap.fps_x10) / 10.0,
                             static_cast<unsigned long>(snap.rx_kbps),
                             static_cast<unsigned long>(snap.last_decode_us),
                             static_cast<unsigned long>(snap.keyframe_reqs),
                             static_cast<unsigned long>(snap.reconnect_count),
                             static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                             static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) / 1024u));
                }
            }
            continue;
        }

        // Backoff gate before fetching a fresh single-use ticket
        const int64_t now_us = esp_timer_get_time();
        if (backoff_until_us > now_us) {
            set_state(NetState::BackoffWait, nullptr);
            continue;
        }

        // 1. Acquire single-use stream ticket via crystal_http POST
        set_state(NetState::FetchTicket, "Fetching stream ticket...");
        const StreamEndpoints probe_ep = build_endpoints_from_base_url(
            cfg.server_url, "", kCrystalP4StreamWidth, kCrystalP4StreamHeight,
            cfg.quality, cfg.fps, cfg.use_delta_v1 ? "delta_v1" : "raw_jpeg");
        if (!probe_ep.valid) {
            set_state(NetState::ConfigError, probe_ep.error ? probe_ep.error : "Invalid URL");
            continue;
        }

        char auth_hdr[540];
        std::snprintf(auth_hdr, sizeof(auth_hdr), "Bearer %s", cfg.jwt_token);
        const crystal_http_header_t headers[2] = {
            {"Authorization", auth_hdr},
            {"Content-Type", "application/json"},
        };
        crystal_http_options_t http_opts{};
        http_opts.url = probe_ep.ticket_url;
        http_opts.timeout_ms = 5000;
        http_opts.max_attempts = 1;
        http_opts.max_body_bytes = 2048;
        http_opts.owner_id = kHttpOwnerId;
        http_opts.method = "POST";
        http_opts.body = "{}";
        http_opts.body_len = 2;
        http_opts.headers = headers;
        http_opts.header_count = 2;

        while (xSemaphoreTake(impl->http_done_sem, 0) == pdTRUE) {}
        impl->http_req_id = crystal_http_get(&http_opts, BubstalNet::Impl::http_ticket_callback, impl);
        if (impl->http_req_id == 0) {
            ESP_LOGW(TAG, "crystal_http_get rejected ticket request (url_len=%u auth_len=%u)",
                     static_cast<unsigned>(std::strlen(probe_ep.ticket_url)),
                     static_cast<unsigned>(std::strlen(auth_hdr)));
            backoff_ms = next_backoff_ms(backoff_ms);
            backoff_until_us = esp_timer_get_time() + static_cast<int64_t>(backoff_ms) * 1000LL;
            set_state(NetState::BackoffWait, "HTTP request rejected");
            continue;
        }

        bool got_http = false;
        const int64_t deadline_us = esp_timer_get_time() + static_cast<int64_t>(kTicketTimeoutMs) * 1000LL;
        while (!impl->stop_requested.load() && !impl->paused.load() &&
               !impl->reconnect_requested.load() &&
               crystal_network_revision() == last_net_rev &&
               crystal_network_has_ip()) {
            if (xSemaphoreTake(impl->http_done_sem, pdMS_TO_TICKS(100)) == pdTRUE) {
                got_http = true;
                break;
            }
            if (esp_timer_get_time() >= deadline_us) break;
        }

        if (!got_http) {
            crystal_http_cancel(impl->http_req_id);
            impl->http_req_id = 0;
            if (!impl->stop_requested.load() && !impl->paused.load()) {
                backoff_ms = next_backoff_ms(backoff_ms);
                backoff_until_us = esp_timer_get_time() + static_cast<int64_t>(backoff_ms) * 1000LL;
                set_state(NetState::BackoffWait, "Ticket request timeout");
            }
            continue;
        }
        impl->http_req_id = 0;

        if (impl->stop_requested.load() || impl->paused.load()) continue;

        bool ticket_ok = false;
        char ticket[160]{};
        char err_msg[64]{};
        if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            ticket_ok = impl->http_ok;
            copy_str(ticket, sizeof(ticket), impl->ticket_buf);
            copy_str(err_msg, sizeof(err_msg), impl->http_err_msg);
            xSemaphoreGive(impl->state_mutex);
        }

        if (!ticket_ok) {
            backoff_ms = next_backoff_ms(backoff_ms);
            backoff_until_us = esp_timer_get_time() + static_cast<int64_t>(backoff_ms) * 1000LL;
            set_state(NetState::BackoffWait, err_msg[0] ? err_msg : "Ticket fetch failed");
            continue;
        }

        // 2. Build full WS URI with fresh single-use ticket and connect
        const StreamEndpoints ws_ep = build_endpoints_from_base_url(
            cfg.server_url, ticket, kCrystalP4StreamWidth, kCrystalP4StreamHeight,
            cfg.quality, cfg.fps, cfg.use_delta_v1 ? "delta_v1" : "raw_jpeg");
        if (!ws_ep.valid) {
            set_state(NetState::ConfigError, ws_ep.error ? ws_ep.error : "Invalid WS URL");
            continue;
        }

        impl->last_applied_seq = 0;
        impl->has_full_frame = false;
        impl->wire_text_count = 0;
        impl->wire_cursor_count = 0;
        impl->wire_bin_count = 0;
        impl->last_jpeg_w = 0;
        impl->last_jpeg_h = 0;
        impl->last_jpeg_sof = 0;
        impl->last_jpeg_samp = 0;
        impl->logged_bad_binary = false;
        impl->ws_connected.store(false);
        impl->ws_drop_event.store(false);
        if (xSemaphoreTake(impl->state_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            impl->pending_slot = -1;
            impl->pending_len = 0;
            impl->active_rx_slot = (impl->decoding_slot == 0) ? 1 : 0;
            impl->reassembler.set_binary_buffer(impl->rx_slots[impl->active_rx_slot], kRxSlotBytes);
            xSemaphoreGive(impl->state_mutex);
        }
        impl->reassembler.reset();

        esp_websocket_client_config_t ws_cfg{};
        ws_cfg.uri = ws_ep.ws_url;
        ws_cfg.disable_auto_reconnect = true;
        ws_cfg.ping_interval_sec = 15;
        ws_cfg.pingpong_timeout_sec = 30;
        ws_cfg.network_timeout_ms = 5000;
        ws_cfg.reconnect_timeout_ms = 5000;
        ws_cfg.buffer_size = 16384;
        ws_cfg.task_stack = 8192;
        ws_cfg.task_prio = 5;
        ws_cfg.task_core_id_set = true;
        ws_cfg.task_core_id = 0;
        ws_cfg.crt_bundle_attach = esp_crt_bundle_attach;

        set_state(NetState::WsConnecting, "Connecting WebSocket...");
        esp_websocket_client_handle_t client = esp_websocket_client_init(&ws_cfg);
        if (!client) {
            backoff_ms = next_backoff_ms(backoff_ms);
            backoff_until_us = esp_timer_get_time() + static_cast<int64_t>(backoff_ms) * 1000LL;
            set_state(NetState::BackoffWait, "WS init failed");
            continue;
        }

        esp_websocket_register_events(client, WEBSOCKET_EVENT_ANY, BubstalNet::Impl::ws_event_handler, impl);
        if (xSemaphoreTake(impl->tx_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
            impl->ws_client = client;
            xSemaphoreGive(impl->tx_mutex);
        } else {
            impl->ws_client = client;
        }
        const esp_err_t start_err = esp_websocket_client_start(client);
        if (start_err != ESP_OK) {
            if (xSemaphoreTake(impl->tx_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                impl->ws_client = nullptr;
                xSemaphoreGive(impl->tx_mutex);
            } else {
                impl->ws_client = nullptr;
            }
            esp_websocket_client_destroy(client);
            backoff_ms = next_backoff_ms(backoff_ms);
            backoff_until_us = esp_timer_get_time() + static_cast<int64_t>(backoff_ms) * 1000LL;
            set_state(NetState::BackoffWait, "WS start failed");
            continue;
        }
        ws_connect_start_us = esp_timer_get_time();
        ESP_LOGI(TAG, "WebSocket connecting (gen=%lu w=%u h=%u q=%u fps=%u proto=%s)",
                 static_cast<unsigned long>(++impl->ws_generation),
                 static_cast<unsigned>(kCrystalP4StreamWidth),
                 static_cast<unsigned>(kCrystalP4StreamHeight),
                 static_cast<unsigned>(cfg.quality),
                 static_cast<unsigned>(cfg.fps),
                 cfg.use_delta_v1 ? "delta_v1" : "raw_jpeg");
    }

    crystal_http_cancel_owner(kHttpOwnerId);
    impl->destroy_ws_client();

    ESP_LOGI(TAG, "net_watchdog exiting");
    if (impl->net_done_sem) {
        xSemaphoreGive(impl->net_done_sem);
    }
    vTaskDelete(NULL);
}

BubstalNet::~BubstalNet()
{
    stop();
}

bool BubstalNet::start(BubstalDecoder *decoder, const BubstalConfig &cfg)
{
    stop();
    if (!decoder || !decoder->initialized()) return false;

    auto *impl = new Impl();
    impl->decoder = decoder;
    impl->cfg = cfg;

    impl->state_mutex = xSemaphoreCreateMutex();
    impl->tx_mutex = xSemaphoreCreateMutex();
    impl->decoder_mutex = xSemaphoreCreateMutex();
    impl->http_done_sem = xSemaphoreCreateBinary();
    impl->net_done_sem = xSemaphoreCreateBinary();
    impl->decode_done_sem = xSemaphoreCreateBinary();

    bool alloc_ok = impl->state_mutex && impl->tx_mutex && impl->decoder_mutex &&
                    impl->http_done_sem && impl->net_done_sem && impl->decode_done_sem;
    for (size_t i = 0; i < kNumRxSlots && alloc_ok; ++i) {
        impl->rx_slots[i] = static_cast<uint8_t *>(
            heap_caps_malloc(kRxSlotBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!impl->rx_slots[i]) alloc_ok = false;
    }
    if (alloc_ok) {
        impl->text_rx_buf = static_cast<uint8_t *>(
            heap_caps_malloc(kTextRxBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!impl->text_rx_buf) alloc_ok = false;
    }

    if (!alloc_ok) {
        impl_ = impl;
        stop();
        return false;
    }

    impl->reassembler.configure(impl->text_rx_buf, kTextRxBytes, impl->rx_slots[0], kRxSlotBytes);
    impl->active_rx_slot = 0;

    impl_ = impl;

    if (xTaskCreatePinnedToCore(BubstalNet::Impl::decode_task_fn, "bubstal_dec", 6144, impl, 6, &impl->decode_task, 1) != pdPASS) {
        stop();
        return false;
    }
    if (xTaskCreatePinnedToCore(BubstalNet::Impl::net_watchdog_fn, "bubstal_net", 6144, impl, 4, &impl->net_task, 0) != pdPASS) {
        stop();
        return false;
    }

    ESP_LOGI(TAG, "BubstalNet started: rx_slots=%u x %u B (PSRAM), text=%u B",
             static_cast<unsigned>(kNumRxSlots), static_cast<unsigned>(kRxSlotBytes),
             static_cast<unsigned>(kTextRxBytes));
    return true;
}

void BubstalNet::stop()
{
    if (!impl_) return;
    Impl *impl = impl_;

    impl->stop_requested.store(true);
    impl->paused.store(true);
    crystal_http_cancel_owner(kHttpOwnerId);
    if (impl->http_done_sem) xSemaphoreGive(impl->http_done_sem);

    if (impl->net_task) {
        xTaskNotifyGive(impl->net_task);
        if (impl->net_done_sem) {
            xSemaphoreTake(impl->net_done_sem, pdMS_TO_TICKS(15000));
        }
        impl->net_task = nullptr;
    }
    if (impl->decode_task) {
        xTaskNotifyGive(impl->decode_task);
        if (impl->decode_done_sem) {
            xSemaphoreTake(impl->decode_done_sem, pdMS_TO_TICKS(5000));
        }
        impl->decode_task = nullptr;
    }

    for (size_t i = 0; i < kNumRxSlots; ++i) {
        if (impl->rx_slots[i]) {
            heap_caps_free(impl->rx_slots[i]);
            impl->rx_slots[i] = nullptr;
        }
    }
    if (impl->text_rx_buf) {
        heap_caps_free(impl->text_rx_buf);
        impl->text_rx_buf = nullptr;
    }

    if (impl->http_done_sem) vSemaphoreDelete(impl->http_done_sem);
    if (impl->net_done_sem) vSemaphoreDelete(impl->net_done_sem);
    if (impl->decode_done_sem) vSemaphoreDelete(impl->decode_done_sem);
    if (impl->decoder_mutex) vSemaphoreDelete(impl->decoder_mutex);
    if (impl->tx_mutex) vSemaphoreDelete(impl->tx_mutex);
    if (impl->state_mutex) vSemaphoreDelete(impl->state_mutex);

    delete impl;
    impl_ = nullptr;
}

void BubstalNet::setPaused(bool paused)
{
    if (!impl_) return;
    impl_->paused.store(paused);
    impl_->notify_net_watchdog();
}

void BubstalNet::updateConfig(const BubstalConfig &cfg)
{
    if (!impl_) return;
    if (xSemaphoreTake(impl_->state_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
        impl_->cfg = cfg;
        xSemaphoreGive(impl_->state_mutex);
    }
    impl_->reconnect_requested.store(true);
    impl_->notify_net_watchdog();
}

void BubstalNet::requestReconnect()
{
    if (!impl_) return;
    impl_->reconnect_requested.store(true);
    impl_->notify_net_watchdog();
}

void BubstalNet::requestKeyframe()
{
    if (!impl_) return;
    impl_->keyframe_requested.store(true);
    if (impl_->decode_task) {
        xTaskNotifyGive(impl_->decode_task);
    }
}

bool BubstalNet::sendText(const char *json)
{
    return impl_ ? impl_->send_ws_text_locked(json) : false;
}

void BubstalNet::snapshotAndConsumeDirty(BubstalTelemetry *out)
{
    if (!out) return;
    if (!impl_) {
        *out = BubstalTelemetry{};
        return;
    }
    if (xSemaphoreTake(impl_->state_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
        *out = impl_->telemetry;
        impl_->telemetry.dirty = BubstalDecoder::DirtyBounds{};
        xSemaphoreGive(impl_->state_mutex);
    }
}

bool BubstalNet::lockDecoder(uint32_t timeout_ms)
{
    if (!impl_ || !impl_->decoder_mutex) return true;
    return xSemaphoreTake(impl_->decoder_mutex, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void BubstalNet::unlockDecoder()
{
    if (impl_ && impl_->decoder_mutex) {
        xSemaphoreGive(impl_->decoder_mutex);
    }
}

#endif // ESP_PLATFORM

} // namespace bubstal
