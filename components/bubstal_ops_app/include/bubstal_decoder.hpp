/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "bubstal_proto.hpp"

namespace bubstal {

// Hardware JPEG decoder + persistent PSRAM RGB565 canvas compositor for ESP32-P4.
// Decodes Baseline SOF0 (YUV 4:2:0/4:2:2/4:4:4/Gray) JPEG slices into an aligned
// PSRAM scratch buffer using driver/jpeg_decode.h, then blits rectangles into the
// persistent 720x448 RGB565 canvas framebuffer.
class BubstalDecoder {
public:
    static constexpr uint16_t kDefaultWidth = kCrystalP4StreamWidth;
    static constexpr uint16_t kDefaultHeight = kCrystalP4StreamHeight;
    static constexpr size_t kMaxInputJpegBytes = 256 * 1024;

    BubstalDecoder() = default;
    ~BubstalDecoder();

    BubstalDecoder(const BubstalDecoder &) = delete;
    BubstalDecoder &operator=(const BubstalDecoder &) = delete;

    bool init(uint16_t canvas_w = kDefaultWidth, uint16_t canvas_h = kDefaultHeight);
    void deinit();

    bool initialized() const { return initialized_; }
    uint16_t width() const { return canvas_w_; }
    uint16_t height() const { return canvas_h_; }
    uint8_t *canvas_fb() { return canvas_fb_; }
    const uint8_t *canvas_fb() const { return canvas_fb_; }
    size_t canvas_bytes() const { return canvas_bytes_; }
    size_t scratch_bytes() const { return scratch_alloc_size_; }
    size_t input_buf_bytes() const { return input_alloc_size_; }

    // Decode a single JPEG slice and blit it into canvas_fb at (x, y) with size (w, h).
    // If w == 0 or h == 0, dimensions are taken from the JPEG SOF0 header.
    bool decode_and_blit_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                              const uint8_t *jpeg_data, size_t jpeg_len,
                              uint32_t *out_decode_us = nullptr);

    // Apply a parsed delta_v1 packet (FULL, DELTA_RECTS, or NOOP_SYNC) to canvas_fb.
    // Returns false if any rect decode fails; out_dirty_bounds receives the bounding box
    // of all modified pixels when out_dirty_bounds != nullptr and at least 1 rect applied.
    struct DirtyBounds {
        bool any = false;
        uint16_t x1 = 0;
        uint16_t y1 = 0;
        uint16_t x2 = 0;
        uint16_t y2 = 0;
    };
    bool apply_packet(const DeltaPacketView &pkt, DirtyBounds *out_dirty_bounds = nullptr,
                      uint32_t *out_decode_us = nullptr);

    // Clear canvas_fb to a solid RGB565 color (little-endian when LV_COLOR_16_SWAP == 0).
    void clear(uint16_t rgb565 = 0x0841);

private:
    bool initialized_ = false;
    uint16_t canvas_w_ = 0;
    uint16_t canvas_h_ = 0;
    size_t canvas_bytes_ = 0;
    uint8_t *canvas_fb_ = nullptr;
    uint8_t *scratch_rgb565_ = nullptr;
    size_t scratch_alloc_size_ = 0;
    uint8_t *input_buf_ = nullptr;
    size_t input_alloc_size_ = 0;
    void *jpgd_handle_ = nullptr;
    void *sw_jpgd_handle_ = nullptr;

    bool decode_sw_and_blit(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                            const uint8_t *jpeg_data, size_t jpeg_len,
                            uint32_t *out_decode_us);
};

} // namespace bubstal
