/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "bubstal_proto.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace bubstal {

namespace {

inline uint16_t read_u16_le(const uint8_t *p)
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_u32_le(const uint8_t *p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline int clamp_int(int val, int lo, int hi)
{
    return std::max(lo, std::min(val, hi));
}

bool valid_jpeg_slice(const uint8_t *data, uint32_t len)
{
    if (!data || len < 4) return false;
    return data[0] == 0xFF && data[1] == 0xD8 && data[len - 2] == 0xFF && data[len - 1] == 0xD9;
}

size_t finalize_snprintf(char *out, size_t cap, int written)
{
    if (!out || cap == 0 || written < 0 || static_cast<size_t>(written) >= cap) {
        if (out && cap > 0) out[0] = '\0';
        return 0;
    }
    return static_cast<size_t>(written);
}

bool append_json_escaped(char *out, size_t cap, size_t *pos, const char *s)
{
    if (!out || !pos || !s) return false;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(s); *p != '\0'; ++p) {
        const unsigned char c = *p;
        char esc[7] = {0};
        const char *rep = nullptr;
        if (c == '"') rep = "\\\"";
        else if (c == '\\') rep = "\\\\";
        else if (c == '\b') rep = "\\b";
        else if (c == '\f') rep = "\\f";
        else if (c == '\n') rep = "\\n";
        else if (c == '\r') rep = "\\r";
        else if (c == '\t') rep = "\\t";
        else if (c < 0x20) {
            std::snprintf(esc, sizeof(esc), "\\u%04x", static_cast<unsigned>(c));
            rep = esc;
        }
        if (rep) {
            const size_t rlen = std::strlen(rep);
            if (*pos + rlen >= cap) return false;
            std::memcpy(out + *pos, rep, rlen);
            *pos += rlen;
        } else {
            if (*pos + 1 >= cap) return false;
            out[*pos] = static_cast<char>(c);
            ++(*pos);
        }
    }
    out[*pos] = '\0';
    return true;
}

bool append_literal(char *out, size_t cap, size_t *pos, const char *lit)
{
    const size_t len = std::strlen(lit);
    if (!out || !pos || *pos + len >= cap) return false;
    std::memcpy(out + *pos, lit, len);
    *pos += len;
    out[*pos] = '\0';
    return true;
}

} // namespace

ParseStatus parse_delta_v1(const uint8_t *buf, size_t len, uint16_t stream_w, uint16_t stream_h,
                           DeltaPacketView *out)
{
    if (!buf || !out || stream_w == 0 || stream_h == 0) {
        return ParseStatus::InvalidArgs;
    }
    *out = DeltaPacketView{};
    if (len < kDeltaHeaderBytes) {
        return ParseStatus::Truncated;
    }
    if (buf[0] != kDeltaMagic0 || buf[1] != kDeltaMagic1) {
        return ParseStatus::BadMagic;
    }
    if (buf[2] != kDeltaVersion) {
        return ParseStatus::UnsupportedVersion;
    }

    const uint8_t raw_type = buf[3];
    if (raw_type != static_cast<uint8_t>(FrameType::Full) &&
        raw_type != static_cast<uint8_t>(FrameType::DeltaRects) &&
        raw_type != static_cast<uint8_t>(FrameType::NoopSync)) {
        return ParseStatus::BadFrameType;
    }
    const auto frame_type = static_cast<FrameType>(raw_type);
    const uint32_t seq = read_u32_le(buf + 4);
    const uint32_t base_seq = read_u32_le(buf + 8);
    const uint16_t rect_count = read_u16_le(buf + 12);
    const uint16_t flags = read_u16_le(buf + 14);

    if (frame_type == FrameType::NoopSync) {
        if (rect_count != 0) return ParseStatus::BadRectCount;
        out->frame_type = frame_type;
        out->seq = seq;
        out->base_seq = base_seq;
        out->flags = flags;
        out->rect_count = 0;
        return ParseStatus::Ok;
    }

    if (frame_type == FrameType::Full && rect_count != 1) {
        return ParseStatus::BadRectCount;
    }
    if (rect_count == 0 || rect_count > kMaxDeltaRects) {
        return ParseStatus::BadRectCount;
    }

    size_t offset = kDeltaHeaderBytes;
    for (uint16_t i = 0; i < rect_count; ++i) {
        if (len - offset < kDeltaRectHeaderBytes) {
            return ParseStatus::Truncated;
        }
        const uint16_t x = read_u16_le(buf + offset);
        const uint16_t y = read_u16_le(buf + offset + 2);
        const uint16_t w = read_u16_le(buf + offset + 4);
        const uint16_t h = read_u16_le(buf + offset + 6);
        const uint32_t jpeg_len = read_u32_le(buf + offset + 8);
        offset += kDeltaRectHeaderBytes;

        if (w == 0 || h == 0 || (x % kMcuAlign) != 0 || (y % kMcuAlign) != 0 ||
            (w % kMcuAlign) != 0 || (h % kMcuAlign) != 0) {
            return ParseStatus::BadAlignment;
        }
        if (static_cast<uint32_t>(x) + w > stream_w || static_cast<uint32_t>(y) + h > stream_h) {
            return ParseStatus::OutOfBounds;
        }
        if (frame_type == FrameType::Full && (x != 0 || y != 0 || w != stream_w || h != stream_h)) {
            return ParseStatus::OutOfBounds;
        }
        if (jpeg_len > len - offset) {
            return ParseStatus::Truncated;
        }
        const uint8_t *jpeg_ptr = buf + offset;
        if (!valid_jpeg_slice(jpeg_ptr, jpeg_len)) {
            return ParseStatus::BadJpegMarkers;
        }
        out->rects[i] = DeltaRectView{x, y, w, h, jpeg_ptr, jpeg_len};
        offset += jpeg_len;
    }

    if (offset != len) {
        return ParseStatus::Truncated;
    }

    out->frame_type = frame_type;
    out->seq = seq;
    out->base_seq = base_seq;
    out->flags = flags;
    out->rect_count = rect_count;
    return ParseStatus::Ok;
}

bool validate_delta_sequence(uint32_t last_applied_seq, bool has_full_frame, const DeltaPacketView &pkt)
{
    if (pkt.seq == 0) return false;
    if (pkt.frame_type == FrameType::Full) {
        return true;
    }
    if (pkt.frame_type == FrameType::NoopSync) {
        return !has_full_frame || pkt.seq >= last_applied_seq;
    }
    if (!has_full_frame) return false;
    return pkt.base_seq == last_applied_seq && pkt.seq > last_applied_seq;
}

Point2D map_viewport_to_remote(int vp_x, int vp_y, int vp_w, int vp_h, int remote_w, int remote_h)
{
    if (vp_w <= 0 || vp_h <= 0 || remote_w <= 0 || remote_h <= 0) {
        return Point2D{0, 0};
    }
    const int cx = clamp_int(vp_x, 0, vp_w - 1);
    const int cy = clamp_int(vp_y, 0, vp_h - 1);
    const int rx = static_cast<int>((static_cast<int64_t>(cx) * remote_w + (vp_w / 2)) / vp_w);
    const int ry = static_cast<int>((static_cast<int64_t>(cy) * remote_h + (vp_h / 2)) / vp_h);
    return Point2D{
        clamp_int(rx, 0, remote_w - 1),
        clamp_int(ry, 0, remote_h - 1),
    };
}

Point2D map_remote_to_viewport(int remote_x, int remote_y, int vp_w, int vp_h, int remote_w, int remote_h)
{
    if (vp_w <= 0 || vp_h <= 0 || remote_w <= 0 || remote_h <= 0) {
        return Point2D{0, 0};
    }
    const int cx = clamp_int(remote_x, 0, remote_w - 1);
    const int cy = clamp_int(remote_y, 0, remote_h - 1);
    const int vx = static_cast<int>((static_cast<int64_t>(cx) * vp_w + (remote_w / 2)) / remote_w);
    const int vy = static_cast<int>((static_cast<int64_t>(cy) * vp_h + (remote_h / 2)) / remote_h);
    return Point2D{
        clamp_int(vx, 0, vp_w - 1),
        clamp_int(vy, 0, vp_h - 1),
    };
}

size_t format_ack_json(char *out, size_t cap, uint32_t seq)
{
    return finalize_snprintf(out, cap,
                             std::snprintf(out, cap, "{\"type\":\"ack\",\"seq\":%lu}",
                                           static_cast<unsigned long>(seq)));
}

size_t format_keyframe_req_json(char *out, size_t cap, uint32_t last_seq)
{
    return finalize_snprintf(
        out, cap,
        std::snprintf(out, cap, "{\"type\":\"keyframe_req\",\"last_seq\":%lu}",
                      static_cast<unsigned long>(last_seq)));
}

size_t format_take_over_json(char *out, size_t cap, bool active)
{
    return finalize_snprintf(
        out, cap, std::snprintf(out, cap, "{\"type\":\"take_over\",\"active\":%s}", active ? "true" : "false"));
}

size_t format_mouse_json(char *out, size_t cap, const char *event_type, int x, int y,
                         const char *button, int click_count, int delta_x, int delta_y)
{
    if (!out || cap == 0 || !event_type) return 0;
    const char *btn = button ? button : "left";
    size_t pos = 0;
    if (std::strcmp(event_type, "mouseWheel") == 0) {
        return finalize_snprintf(
            out, cap,
            std::snprintf(out, cap,
                          "{\"type\":\"mouse\",\"eventType\":\"mouseWheel\",\"x\":%d,\"y\":%d,\"deltaX\":%d,\"deltaY\":%d}",
                          x, y, delta_x, delta_y));
    }
    if (!append_literal(out, cap, &pos, "{\"type\":\"mouse\",\"eventType\":\"") ||
        !append_json_escaped(out, cap, &pos, event_type) ||
        !append_literal(out, cap, &pos, "\"")) {
        out[0] = '\0';
        return 0;
    }
    char tail[128];
    int n = 0;
    if (std::strcmp(event_type, "mouseMoved") == 0) {
        n = std::snprintf(tail, sizeof(tail), ",\"x\":%d,\"y\":%d,\"button\":\"", x, y);
        if (n <= 0 || static_cast<size_t>(n) >= sizeof(tail) ||
            !append_literal(out, cap, &pos, tail) ||
            !append_json_escaped(out, cap, &pos, btn) ||
            !append_literal(out, cap, &pos, "\"}")) {
            out[0] = '\0';
            return 0;
        }
        return pos;
    }
    n = std::snprintf(tail, sizeof(tail), ",\"x\":%d,\"y\":%d,\"button\":\"", x, y);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(tail) ||
        !append_literal(out, cap, &pos, tail) ||
        !append_json_escaped(out, cap, &pos, btn)) {
        out[0] = '\0';
        return 0;
    }
    n = std::snprintf(tail, sizeof(tail), "\",\"clickCount\":%d}", click_count);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(tail) || !append_literal(out, cap, &pos, tail)) {
        out[0] = '\0';
        return 0;
    }
    return pos;
}

size_t format_key_json(char *out, size_t cap, const char *event_type, const char *key,
                       const char *code, const char *text)
{
    if (!out || cap == 0 || !event_type || !key || !code) return 0;
    size_t pos = 0;
    if (!append_literal(out, cap, &pos, "{\"type\":\"key\",\"eventType\":\"") ||
        !append_json_escaped(out, cap, &pos, event_type) ||
        !append_literal(out, cap, &pos, "\",\"key\":\"") ||
        !append_json_escaped(out, cap, &pos, key) ||
        !append_literal(out, cap, &pos, "\",\"code\":\"") ||
        !append_json_escaped(out, cap, &pos, code) ||
        !append_literal(out, cap, &pos, "\"")) {
        out[0] = '\0';
        return 0;
    }
    if (text && text[0] != '\0') {
        if (!append_literal(out, cap, &pos, ",\"text\":\"") ||
            !append_json_escaped(out, cap, &pos, text) ||
            !append_literal(out, cap, &pos, "\"")) {
            out[0] = '\0';
            return 0;
        }
    }
    if (!append_literal(out, cap, &pos, "}")) {
        out[0] = '\0';
        return 0;
    }
    return pos;
}

StreamEndpoints build_endpoints_from_base_url(const char *base_url, const char *ticket,
                                              uint16_t width, uint16_t height,
                                              uint8_t quality, uint8_t fps,
                                              const char *proto)
{
    StreamEndpoints ep{};
    if (!base_url || base_url[0] == '\0') {
        ep.error = "empty_url";
        return ep;
    }

    const char *http_scheme = nullptr;
    const char *ws_scheme = nullptr;
    const char *host_start = nullptr;
    if (std::strncmp(base_url, "http://", 7) == 0) {
        http_scheme = "http://";
        ws_scheme = "ws://";
        host_start = base_url + 7;
    } else if (std::strncmp(base_url, "https://", 8) == 0) {
        http_scheme = "https://";
        ws_scheme = "wss://";
        host_start = base_url + 8;
    } else {
        ep.error = "unsupported_scheme";
        return ep;
    }

    if (host_start[0] == '\0' || host_start[0] == '/') {
        ep.error = "missing_host";
        return ep;
    }

    // Extract authority (host[:port]) up to first '/' or end, stripping trailing slash.
    const char *slash = std::strchr(host_start, '/');
    size_t auth_len = slash ? static_cast<size_t>(slash - host_start) : std::strlen(host_start);
    if (auth_len == 0 || auth_len >= 160) {
        ep.error = "invalid_host";
        return ep;
    }
    char authority[160];
    std::memcpy(authority, host_start, auth_len);
    authority[auth_len] = '\0';

    // Reject loopback addresses on MCU (localhost / 127.0.0.1 / [::1]).
    char host_only[160];
    std::memcpy(host_only, authority, auth_len + 1);
    if (host_only[0] == '[') {
        char *rb = std::strchr(host_only, ']');
        if (rb) *(rb + 1) = '\0';
    } else {
        char *colon = std::strchr(host_only, ':');
        if (colon) *colon = '\0';
    }
    auto eq_ci = [](const char *a, const char *b) {
        while (*a && *b) {
            char ca = (*a >= 'A' && *a <= 'Z') ? static_cast<char>(*a + 32) : *a;
            char cb = (*b >= 'A' && *b <= 'Z') ? static_cast<char>(*b + 32) : *b;
            if (ca != cb) return false;
            ++a;
            ++b;
        }
        return *a == '\0' && *b == '\0';
    };
    if (eq_ci(host_only, "localhost") || std::strcmp(host_only, "127.0.0.1") == 0 ||
        std::strcmp(host_only, "[::1]") == 0 || std::strcmp(host_only, "::1") == 0 ||
        std::strcmp(host_only, "0.0.0.0") == 0) {
        ep.error = "loopback_disallowed_on_mcu";
        return ep;
    }

    const int nt = std::snprintf(ep.ticket_url, sizeof(ep.ticket_url),
                                 "%s%s/api/v1/agent/browser/stream-ticket",
                                 http_scheme, authority);
    if (nt <= 0 || static_cast<size_t>(nt) >= sizeof(ep.ticket_url)) {
        ep.error = "ticket_url_overflow";
        return ep;
    }

    const char *safe_ticket = ticket ? ticket : "";
    const char *safe_proto = (proto && proto[0] != '\0') ? proto : "delta_v1";
    const int nw = std::snprintf(
        ep.ws_url, sizeof(ep.ws_url),
        "%s%s/api/v1/agent/browser/stream?ticket=%s&w=%u&h=%u&q=%u&fps=%u&proto=%s",
        ws_scheme, authority, safe_ticket,
        static_cast<unsigned>(width), static_cast<unsigned>(height),
        static_cast<unsigned>(quality), static_cast<unsigned>(fps), safe_proto);
    if (nw <= 0 || static_cast<size_t>(nw) >= sizeof(ep.ws_url)) {
        ep.error = "ws_url_overflow";
        return ep;
    }

    ep.valid = true;
    ep.error = nullptr;
    return ep;
}

const char *parse_status_name(ParseStatus status)
{
    switch (status) {
        case ParseStatus::Ok: return "ok";
        case ParseStatus::InvalidArgs: return "invalid_args";
        case ParseStatus::Truncated: return "truncated";
        case ParseStatus::BadMagic: return "bad_magic";
        case ParseStatus::UnsupportedVersion: return "unsupported_version";
        case ParseStatus::BadFrameType: return "bad_frame_type";
        case ParseStatus::BadRectCount: return "bad_rect_count";
        case ParseStatus::BadAlignment: return "bad_alignment";
        case ParseStatus::OutOfBounds: return "out_of_bounds";
        case ParseStatus::BadJpegMarkers: return "bad_jpeg_markers";
    }
    return "unknown";
}

void WsReassembler::configure(uint8_t *text_buf, size_t text_cap, uint8_t *bin_buf, size_t bin_cap)
{
    text_buf_ = text_buf;
    text_cap_ = text_cap;
    bin_buf_ = bin_buf;
    bin_cap_ = bin_cap;
    reset();
}

void WsReassembler::set_binary_buffer(uint8_t *bin_buf, size_t bin_cap)
{
    bin_buf_ = bin_buf;
    bin_cap_ = bin_cap;
}

void WsReassembler::reset()
{
    active_ = false;
    dropping_ = false;
    active_opcode_ = 0;
    received_ = 0;
}

WsReassembler::Result WsReassembler::feed(uint8_t op_code, bool fin, int payload_len, int payload_offset,
                                          const uint8_t *chunk, int chunk_len)
{
    Result out{};
    if (op_code >= 0x08) {
        out.status = Status::IgnoreControl;
        return out;
    }
    if (chunk_len < 0 || payload_offset < 0 || (!chunk && chunk_len > 0)) {
        reset();
        out.status = Status::ProtocolError;
        return out;
    }

    const bool end_of_ws_frame =
        (payload_len <= 0) || (static_cast<int64_t>(payload_offset) + chunk_len >= payload_len);
    const bool complete = fin && end_of_ws_frame;

    if (dropping_) {
        if (complete) {
            dropping_ = false;
        }
        out.status = Status::NeedMore;
        return out;
    }

    if (op_code == 0x01 || op_code == 0x02) {
        if (!active_ || payload_offset == 0) {
            active_ = true;
            active_opcode_ = op_code;
            received_ = 0;
        } else if (op_code != active_opcode_) {
            reset();
            dropping_ = !complete;
            out.status = Status::ProtocolError;
            return out;
        }
    } else if (op_code == 0x00) {
        if (!active_) {
            dropping_ = !complete;
            out.status = Status::ProtocolError;
            return out;
        }
    } else {
        reset();
        dropping_ = !complete;
        out.status = Status::ProtocolError;
        return out;
    }

    uint8_t *dst = (active_opcode_ == 0x01) ? text_buf_ : bin_buf_;
    const size_t cap = (active_opcode_ == 0x01) ? text_cap_ : bin_cap_;
    const size_t extra = (active_opcode_ == 0x01) ? 1 : 0;

    if (!dst || cap <= extra ||
        (payload_len > 0 && payload_offset == 0 && static_cast<size_t>(payload_len) + extra > cap) ||
        received_ + static_cast<size_t>(chunk_len) + extra > cap) {
        reset();
        dropping_ = !complete;
        out.status = Status::Overflow;
        return out;
    }

    if (chunk_len > 0) {
        std::memcpy(dst + received_, chunk, static_cast<size_t>(chunk_len));
        received_ += static_cast<size_t>(chunk_len);
    }

    if (!complete) {
        out.status = Status::NeedMore;
        return out;
    }

    if (active_opcode_ == 0x01) {
        dst[received_] = '\0';
        out.status = Status::ReadyText;
    } else {
        out.status = Status::ReadyBinary;
    }
    out.data = dst;
    out.len = received_;
    active_ = false;
    active_opcode_ = 0;
    received_ = 0;
    return out;
}

const char *net_state_name(NetState state)
{
    switch (state) {
        case NetState::Idle: return "IDLE";
        case NetState::ConfigError: return "CONFIG_ERROR";
        case NetState::NetDown: return "NET_DOWN";
        case NetState::FetchTicket: return "FETCH_TICKET";
        case NetState::WsConnecting: return "WS_CONNECTING";
        case NetState::Streaming: return "STREAMING";
        case NetState::BackoffWait: return "BACKOFF_WAIT";
    }
    return "UNKNOWN";
}

uint32_t next_backoff_ms(uint32_t current_ms)
{
    if (current_ms == 0) return 1000;
    if (current_ms >= 15000) return 15000;
    const uint32_t doubled = current_ms * 2;
    return doubled > 15000 ? 15000 : doubled;
}

} // namespace bubstal
