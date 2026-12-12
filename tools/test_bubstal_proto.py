#!/usr/bin/env python3
"""Host-side unit tests for components/bubstal_ops_app/src/bubstal_proto.cpp."""

from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PROTO_CPP = ROOT / "components/bubstal_ops_app/src/bubstal_proto.cpp"
PROTO_INC = ROOT / "components/bubstal_ops_app/include"

TEST_HARNESS = r"""
#include "bubstal_proto.hpp"

#include <cassert>
#include <cstring>
#include <string>
#include <vector>

using namespace bubstal;

namespace {

void push_u16(std::vector<uint8_t> &out, uint16_t v)
{
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void push_u32(std::vector<uint8_t> &out, uint32_t v)
{
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

std::vector<uint8_t> fake_jpeg(uint8_t fill = 0x42, size_t body = 8)
{
    std::vector<uint8_t> j;
    j.push_back(0xFF);
    j.push_back(0xD8);
    for (size_t i = 0; i < body; ++i) j.push_back(fill);
    j.push_back(0xFF);
    j.push_back(0xD9);
    return j;
}

std::vector<uint8_t> make_packet(uint8_t frame_type, uint32_t seq, uint32_t base_seq,
                                 const std::vector<std::tuple<uint16_t, uint16_t, uint16_t, uint16_t, std::vector<uint8_t>>> &rects,
                                 uint16_t flags = 0)
{
    std::vector<uint8_t> pkt;
    pkt.push_back(kDeltaMagic0);
    pkt.push_back(kDeltaMagic1);
    pkt.push_back(kDeltaVersion);
    pkt.push_back(frame_type);
    push_u32(pkt, seq);
    push_u32(pkt, base_seq);
    push_u16(pkt, static_cast<uint16_t>(rects.size()));
    push_u16(pkt, flags);
    for (const auto &r : rects) {
        push_u16(pkt, std::get<0>(r));
        push_u16(pkt, std::get<1>(r));
        push_u16(pkt, std::get<2>(r));
        push_u16(pkt, std::get<3>(r));
        const auto &j = std::get<4>(r);
        push_u32(pkt, static_cast<uint32_t>(j.size()));
        pkt.insert(pkt.end(), j.begin(), j.end());
    }
    return pkt;
}

void test_parse_full_and_delta()
{
    auto j_full = fake_jpeg(0x11, 20);
    auto pkt_full = make_packet(0x01, 1, 0, {{0, 0, 720, 448, j_full}}, 1);

    DeltaPacketView view{};
    assert(parse_delta_v1(pkt_full.data(), pkt_full.size(), 720, 448, &view) == ParseStatus::Ok);
    assert(view.frame_type == FrameType::Full);
    assert(view.seq == 1);
    assert(view.base_seq == 0);
    assert(view.flags == 1);
    assert(view.rect_count == 1);
    assert(view.rects[0].x == 0 && view.rects[0].y == 0);
    assert(view.rects[0].w == 720 && view.rects[0].h == 448);
    assert(view.rects[0].jpeg_len == j_full.size());
    assert(std::memcmp(view.rects[0].jpeg, j_full.data(), j_full.size()) == 0);
    assert(validate_delta_sequence(0, false, view));

    auto j1 = fake_jpeg(0x22, 10);
    auto j2 = fake_jpeg(0x33, 14);
    auto pkt_delta = make_packet(0x02, 2, 1, {{16, 32, 64, 48, j1}, {640, 400, 80, 48, j2}});
    assert(parse_delta_v1(pkt_delta.data(), pkt_delta.size(), 720, 448, &view) == ParseStatus::Ok);
    assert(view.frame_type == FrameType::DeltaRects);
    assert(view.seq == 2);
    assert(view.base_seq == 1);
    assert(view.rect_count == 2);
    assert(view.rects[1].x == 640 && view.rects[1].y == 400);
    assert(validate_delta_sequence(1, true, view));
    assert(!validate_delta_sequence(0, false, view));
    assert(!validate_delta_sequence(3, true, view));

    auto pkt_noop = make_packet(0x03, 2, 2, {});
    assert(parse_delta_v1(pkt_noop.data(), pkt_noop.size(), 720, 448, &view) == ParseStatus::Ok);
    assert(view.frame_type == FrameType::NoopSync);
    assert(validate_delta_sequence(2, true, view));
}

void test_parse_errors()
{
    DeltaPacketView view{};
    auto j = fake_jpeg(0x55, 6);

    auto bad_magic = make_packet(0x01, 1, 0, {{0, 0, 720, 448, j}});
    bad_magic[0] = 'X';
    assert(parse_delta_v1(bad_magic.data(), bad_magic.size(), 720, 448, &view) == ParseStatus::BadMagic);

    auto bad_ver = make_packet(0x01, 1, 0, {{0, 0, 720, 448, j}});
    bad_ver[2] = 0x02;
    assert(parse_delta_v1(bad_ver.data(), bad_ver.size(), 720, 448, &view) == ParseStatus::UnsupportedVersion);

    auto bad_type = make_packet(0x09, 1, 0, {{0, 0, 720, 448, j}});
    assert(parse_delta_v1(bad_type.data(), bad_type.size(), 720, 448, &view) == ParseStatus::BadFrameType);

    auto partial_full = make_packet(0x01, 1, 0, {{0, 0, 320, 240, j}});
    assert(parse_delta_v1(partial_full.data(), partial_full.size(), 720, 448, &view) == ParseStatus::OutOfBounds);

    auto bad_align = make_packet(0x02, 2, 1, {{8, 0, 32, 32, j}});
    assert(parse_delta_v1(bad_align.data(), bad_align.size(), 720, 448, &view) == ParseStatus::BadAlignment);

    auto oob = make_packet(0x02, 2, 1, {{704, 432, 32, 32, j}});
    assert(parse_delta_v1(oob.data(), oob.size(), 720, 448, &view) == ParseStatus::OutOfBounds);

    auto bad_jpeg = make_packet(0x02, 2, 1, {{0, 0, 32, 32, {0xFF, 0xD8, 0x00, 0x00}}});
    assert(parse_delta_v1(bad_jpeg.data(), bad_jpeg.size(), 720, 448, &view) == ParseStatus::BadJpegMarkers);

    auto truncated = make_packet(0x01, 1, 0, {{0, 0, 720, 448, j}});
    assert(parse_delta_v1(truncated.data(), truncated.size() - 1, 720, 448, &view) == ParseStatus::Truncated);

    auto trailing = make_packet(0x01, 1, 0, {{0, 0, 720, 448, j}});
    trailing.push_back(0x00);
    assert(parse_delta_v1(trailing.data(), trailing.size(), 720, 448, &view) == ParseStatus::Truncated);
}

void test_coordinate_mapping()
{
    auto p0 = map_viewport_to_remote(0, 0, 720, 448);
    assert(p0.x == 0 && p0.y == 0);

    auto p_mid = map_viewport_to_remote(360, 224, 720, 448);
    assert(p_mid.x == 640 && p_mid.y == 400);

    auto p_max = map_viewport_to_remote(999, 999, 720, 448);
    assert(p_max.x == 1278 && p_max.y == 798);

    auto p_neg = map_viewport_to_remote(-10, -5, 720, 448);
    assert(p_neg.x == 0 && p_neg.y == 0);

    auto v_mid = map_remote_to_viewport(640, 400, 720, 448);
    assert(v_mid.x == 360 && v_mid.y == 224);

    auto v_max = map_remote_to_viewport(1279, 799, 720, 448);
    assert(v_max.x == 719 && v_max.y == 447);

    // Also ensure extreme upper clamp works when scaling up from smaller viewports
    auto p_edge = map_viewport_to_remote(9999, 9999, 100, 100, 1280, 800);
    assert(p_edge.x <= 1279 && p_edge.y <= 799);
}

void test_json_formatters()
{
    char buf[256];
    assert(format_ack_json(buf, sizeof(buf), 42) > 0);
    assert(std::string(buf) == "{\"type\":\"ack\",\"seq\":42}");

    assert(format_keyframe_req_json(buf, sizeof(buf), 17) > 0);
    assert(std::string(buf) == "{\"type\":\"keyframe_req\",\"last_seq\":17}");

    assert(format_take_over_json(buf, sizeof(buf), true) > 0);
    assert(std::string(buf) == "{\"type\":\"take_over\",\"active\":true}");

    assert(format_mouse_json(buf, sizeof(buf), "mousePressed", 640, 400, "left", 1) > 0);
    assert(std::string(buf) == "{\"type\":\"mouse\",\"eventType\":\"mousePressed\",\"x\":640,\"y\":400,\"button\":\"left\",\"clickCount\":1}");

    assert(format_mouse_json(buf, sizeof(buf), "mouseMoved", 645, 402, "left", 0) > 0);
    assert(std::string(buf) == "{\"type\":\"mouse\",\"eventType\":\"mouseMoved\",\"x\":645,\"y\":402,\"button\":\"left\"}");

    assert(format_mouse_json(buf, sizeof(buf), "mouseWheel", 640, 400, "left", 0, 0, 120) > 0);
    assert(std::string(buf) == "{\"type\":\"mouse\",\"eventType\":\"mouseWheel\",\"x\":640,\"y\":400,\"deltaX\":0,\"deltaY\":120}");

    assert(format_key_json(buf, sizeof(buf), "keyDown", "5", "Digit5", "5") > 0);
    assert(std::string(buf) == "{\"type\":\"key\",\"eventType\":\"keyDown\",\"key\":\"5\",\"code\":\"Digit5\",\"text\":\"5\"}");

    assert(format_key_json(buf, sizeof(buf), "keyUp", "Enter", "Enter", nullptr) > 0);
    assert(std::string(buf) == "{\"type\":\"key\",\"eventType\":\"keyUp\",\"key\":\"Enter\",\"code\":\"Enter\"}");

    assert(format_key_json(buf, sizeof(buf), "keyDown", "\"", "Quote", "\"") > 0);
    assert(std::string(buf) == "{\"type\":\"key\",\"eventType\":\"keyDown\",\"key\":\"\\\"\",\"code\":\"Quote\",\"text\":\"\\\"\"}");

    char tiny[8];
    assert(format_ack_json(tiny, sizeof(tiny), 1) == 0);
    assert(tiny[0] == '\0');
}

void test_endpoint_builder()
{
    auto ok_http = build_endpoints_from_base_url("http://192.168.1.50:8787/", "t123", 720, 448, 45, 15, "delta_v1");
    assert(ok_http.valid);
    assert(std::string(ok_http.ticket_url) == "http://192.168.1.50:8787/api/v1/agent/browser/stream-ticket");
    assert(std::string(ok_http.ws_url) == "ws://192.168.1.50:8787/api/v1/agent/browser/stream?ticket=t123&w=720&h=448&q=45&fps=15&proto=delta_v1");

    auto ok_https = build_endpoints_from_base_url("https://proxy.lan:8787", "abc", 720, 448, 45, 15, "raw_jpeg");
    assert(ok_https.valid);
    assert(std::string(ok_https.ticket_url) == "https://proxy.lan:8787/api/v1/agent/browser/stream-ticket");
    assert(std::string(ok_https.ws_url) == "wss://proxy.lan:8787/api/v1/agent/browser/stream?ticket=abc&w=720&h=448&q=45&fps=15&proto=raw_jpeg");

    auto bad_loopback1 = build_endpoints_from_base_url("http://127.0.0.1:8787", "t");
    assert(!bad_loopback1.valid && std::string(bad_loopback1.error) == "loopback_disallowed_on_mcu");

    auto bad_loopback2 = build_endpoints_from_base_url("http://LOCALHOST:8787", "t");
    assert(!bad_loopback2.valid && std::string(bad_loopback2.error) == "loopback_disallowed_on_mcu");

    auto bad_scheme = build_endpoints_from_base_url("ftp://192.168.1.50:8787", "t");
    assert(!bad_scheme.valid && std::string(bad_scheme.error) == "unsupported_scheme");
}

void test_ws_reassembler_and_backoff()
{
    uint8_t text_buf[64]{};
    uint8_t bin_buf_a[128]{};
    uint8_t bin_buf_b[128]{};

    WsReassembler asm_rx;
    asm_rx.configure(text_buf, sizeof(text_buf), bin_buf_a, sizeof(bin_buf_a));

    // 1. Read-chunked single WS binary frame (same op_code=0x02, payload_offset advances)
    const uint8_t part1[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    const uint8_t part2[6] = {11, 12, 13, 14, 15, 16};
    auto r1 = asm_rx.feed(0x02, true, 16, 0, part1, 10);
    assert(r1.status == WsReassembler::Status::NeedMore);

    // Interleaved ping control frame must not disturb reassembly
    const uint8_t ping[2] = {0xAA, 0xBB};
    auto rp = asm_rx.feed(0x09, true, 2, 0, ping, 2);
    assert(rp.status == WsReassembler::Status::IgnoreControl);

    auto r2 = asm_rx.feed(0x02, true, 16, 10, part2, 6);
    assert(r2.status == WsReassembler::Status::ReadyBinary);
    assert(r2.len == 16);
    assert(r2.data == bin_buf_a);
    assert(r2.data[0] == 1 && r2.data[15] == 16);

    // Swap binary buffer as net event loop does
    asm_rx.set_binary_buffer(bin_buf_b, sizeof(bin_buf_b));

    // 2. RFC 6455 fragmented text message (fin=0 op=0x01 -> fin=1 op=0x00)
    const char *t1 = "{\"type\":\"cur";
    const char *t2 = "sor\"}";
    auto rt1 = asm_rx.feed(0x01, false, 12, 0, reinterpret_cast<const uint8_t *>(t1), 12);
    assert(rt1.status == WsReassembler::Status::NeedMore);
    auto rt2 = asm_rx.feed(0x00, true, 5, 0, reinterpret_cast<const uint8_t *>(t2), 5);
    assert(rt2.status == WsReassembler::Status::ReadyText);
    assert(rt2.len == 17);
    assert(std::string(reinterpret_cast<const char *>(rt2.data)) == "{\"type\":\"cursor\"}");

    // 3. Overflow binary frame must reject and drain trailing fragment cleanly
    uint8_t big_head[80]{};
    auto ro1 = asm_rx.feed(0x02, false, 80, 0, big_head, 80);
    assert(ro1.status == WsReassembler::Status::NeedMore);
    auto ro2 = asm_rx.feed(0x00, true, 80, 0, big_head, 80);
    assert(ro2.status == WsReassembler::Status::Overflow);

    // Next normal binary frame recovers cleanly
    auto ok_after = asm_rx.feed(0x02, true, 4, 0, part1, 4);
    assert(ok_after.status == WsReassembler::Status::ReadyBinary);
    assert(ok_after.len == 4);

    // 4. Backoff schedule: 1s -> 2s -> 4s -> 8s -> 15s -> 15s
    assert(next_backoff_ms(0) == 1000);
    assert(next_backoff_ms(1000) == 2000);
    assert(next_backoff_ms(2000) == 4000);
    assert(next_backoff_ms(4000) == 8000);
    assert(next_backoff_ms(8000) == 15000);
    assert(next_backoff_ms(15000) == 15000);
    assert(std::string(net_state_name(NetState::Streaming)) == "STREAMING");
}

} // namespace

int main()
{
    test_parse_full_and_delta();
    test_parse_errors();
    test_coordinate_mapping();
    test_json_formatters();
    test_endpoint_builder();
    test_ws_reassembler_and_backoff();
    return 0;
}
"""


def main() -> None:
    with tempfile.TemporaryDirectory() as tmpdir:
        tmp = Path(tmpdir)
        test_cpp = tmp / "test_bubstal_proto.cpp"
        test_bin = tmp / "test_bubstal_proto"
        test_cpp.write_text(TEST_HARNESS, encoding="utf-8")
        subprocess.run(
            [
                "c++",
                "-std=c++17",
                "-Wall",
                "-Wextra",
                "-Werror",
                f"-I{PROTO_INC}",
                str(PROTO_CPP),
                str(test_cpp),
                "-o",
                str(test_bin),
            ],
            check=True,
        )
        subprocess.run([str(test_bin)], check=True)
    print("test_bubstal_proto: ALL PASSED")


if __name__ == "__main__":
    main()
