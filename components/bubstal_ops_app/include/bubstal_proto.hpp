/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace bubstal {

inline constexpr uint8_t kDeltaMagic0 = 0x42; // 'B'
inline constexpr uint8_t kDeltaMagic1 = 0x53; // 'S'
inline constexpr uint8_t kDeltaVersion = 0x01;
inline constexpr size_t kDeltaHeaderBytes = 16;
inline constexpr size_t kDeltaRectHeaderBytes = 12;
inline constexpr size_t kMaxDeltaRects = 16;
inline constexpr uint16_t kMcuAlign = 16;

inline constexpr int kDefaultRemoteWidth = 1280;
inline constexpr int kDefaultRemoteHeight = 800;
inline constexpr int kCrystalP4StreamWidth = 720;
inline constexpr int kCrystalP4StreamHeight = 448;

enum class FrameType : uint8_t {
    Full = 0x01,
    DeltaRects = 0x02,
    NoopSync = 0x03,
};

enum class ParseStatus : uint8_t {
    Ok = 0,
    InvalidArgs,
    Truncated,
    BadMagic,
    UnsupportedVersion,
    BadFrameType,
    BadRectCount,
    BadAlignment,
    OutOfBounds,
    BadJpegMarkers,
};

struct DeltaRectView {
    uint16_t x = 0;
    uint16_t y = 0;
    uint16_t w = 0;
    uint16_t h = 0;
    const uint8_t *jpeg = nullptr;
    uint32_t jpeg_len = 0;
};

struct DeltaPacketView {
    FrameType frame_type = FrameType::Full;
    uint32_t seq = 0;
    uint32_t base_seq = 0;
    uint16_t flags = 0;
    uint16_t rect_count = 0;
    DeltaRectView rects[kMaxDeltaRects]{};
};

struct Point2D {
    int x = 0;
    int y = 0;
};

ParseStatus parse_delta_v1(const uint8_t *buf, size_t len, uint16_t stream_w, uint16_t stream_h,
                           DeltaPacketView *out);

// Returns true if the packet can be safely applied on top of last_applied_seq.
// FULL and NOOP_SYNC packets are always valid as long as seq >= 1 (or seq == last_applied_seq for NOOP).
bool validate_delta_sequence(uint32_t last_applied_seq, bool has_full_frame, const DeltaPacketView &pkt);

Point2D map_viewport_to_remote(int vp_x, int vp_y, int vp_w, int vp_h,
                               int remote_w = kDefaultRemoteWidth,
                               int remote_h = kDefaultRemoteHeight);

Point2D map_remote_to_viewport(int remote_x, int remote_y, int vp_w, int vp_h,
                               int remote_w = kDefaultRemoteWidth,
                               int remote_h = kDefaultRemoteHeight);

size_t format_ack_json(char *out, size_t cap, uint32_t seq);
size_t format_keyframe_req_json(char *out, size_t cap, uint32_t last_seq);
size_t format_take_over_json(char *out, size_t cap, bool active);
size_t format_mouse_json(char *out, size_t cap, const char *event_type, int x, int y,
                         const char *button, int click_count, int delta_x = 0, int delta_y = 0);
size_t format_key_json(char *out, size_t cap, const char *event_type, const char *key,
                       const char *code, const char *text);

struct StreamEndpoints {
    bool valid = false;
    char ticket_url[256]{};
    char ws_url[320]{};
    const char *error = nullptr;
};

// Derives POST /stream-ticket and WS /stream URLs from a user-configured LAN proxy
// or server base URL (e.g., "http://192.168.1.50:8787" or "https://proxy.lan:8787").
// Rejects localhost / 127.0.0.1 because loopback on ESP32-P4 refers to the MCU itself.
StreamEndpoints build_endpoints_from_base_url(const char *base_url, const char *ticket,
                                              uint16_t width = kCrystalP4StreamWidth,
                                              uint16_t height = kCrystalP4StreamHeight,
                                              uint8_t quality = 45, uint8_t fps = 15,
                                              const char *proto = "delta_v1");

const char *parse_status_name(ParseStatus status);

// Pure WebSocket frame/fragment reassembler (handles both payload_offset chunking
// and RFC 6455 FIN=0 -> opcode=0x00 continuations while ignoring control frames).
class WsReassembler {
public:
    enum class Status : uint8_t {
        NeedMore = 0,
        ReadyText,
        ReadyBinary,
        IgnoreControl,
        Overflow,
        ProtocolError,
    };

    struct Result {
        Status status = Status::NeedMore;
        const uint8_t *data = nullptr;
        size_t len = 0;
    };

    void configure(uint8_t *text_buf, size_t text_cap, uint8_t *bin_buf, size_t bin_cap);
    void set_binary_buffer(uint8_t *bin_buf, size_t bin_cap);
    void reset();

    Result feed(uint8_t op_code, bool fin, int payload_len, int payload_offset,
                const uint8_t *chunk, int chunk_len);

private:
    uint8_t *text_buf_ = nullptr;
    size_t text_cap_ = 0;
    uint8_t *bin_buf_ = nullptr;
    size_t bin_cap_ = 0;

    bool active_ = false;
    bool dropping_ = false;
    uint8_t active_opcode_ = 0;
    size_t received_ = 0;
};

enum class NetState : uint8_t {
    Idle = 0,
    ConfigError,
    NetDown,
    FetchTicket,
    WsConnecting,
    Streaming,
    BackoffWait,
};

const char *net_state_name(NetState state);
uint32_t next_backoff_ms(uint32_t current_ms);

} // namespace bubstal
