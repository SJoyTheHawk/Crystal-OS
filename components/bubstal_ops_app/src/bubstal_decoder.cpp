/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "bubstal_decoder.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#ifdef ESP_PLATFORM
#include "driver/jpeg_decode.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_jpeg_dec.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lvgl.h"
#endif

namespace bubstal {

namespace {
#ifdef ESP_PLATFORM
const char *TAG = "bubstal_dec";
#endif

inline uint16_t align_up_16(uint16_t v)
{
    return static_cast<uint16_t>((v + 15u) & ~15u);
}

inline uint16_t rgb888_to_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}
} // namespace

BubstalDecoder::~BubstalDecoder()
{
    deinit();
}

bool BubstalDecoder::init(uint16_t canvas_w, uint16_t canvas_h)
{
    if (initialized_) {
        return true;
    }
    if (canvas_w == 0 || canvas_h == 0 || (canvas_w % 16) != 0 || (canvas_h % 16) != 0) {
        return false;
    }

    canvas_w_ = canvas_w;
    canvas_h_ = canvas_h;
    canvas_bytes_ = static_cast<size_t>(canvas_w_) * static_cast<size_t>(canvas_h_) * 2u;

#ifdef ESP_PLATFORM
    canvas_fb_ = static_cast<uint8_t *>(
        heap_caps_aligned_calloc(64, 1, canvas_bytes_, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!canvas_fb_) {
        ESP_LOGE(TAG, "Failed to allocate canvas_fb (%zu bytes)", canvas_bytes_);
        deinit();
        return false;
    }

    jpeg_decode_memory_alloc_cfg_t out_mem_cfg = {
        .buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER,
    };
    scratch_rgb565_ = static_cast<uint8_t *>(
        jpeg_alloc_decoder_mem(canvas_bytes_, &out_mem_cfg, &scratch_alloc_size_));
    if (!scratch_rgb565_) {
        ESP_LOGE(TAG, "Failed to allocate scratch_rgb565 (%zu bytes)", canvas_bytes_);
        deinit();
        return false;
    }

    jpeg_decode_memory_alloc_cfg_t in_mem_cfg = {
        .buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER,
    };
    input_buf_ = static_cast<uint8_t *>(
        jpeg_alloc_decoder_mem(kMaxInputJpegBytes, &in_mem_cfg, &input_alloc_size_));
    if (!input_buf_) {
        ESP_LOGE(TAG, "Failed to allocate input_buf (%zu bytes)", kMaxInputJpegBytes);
        deinit();
        return false;
    }

    jpeg_decode_engine_cfg_t eng_cfg = {
        .intr_priority = 1,
        .timeout_ms = 100,
        .flags = {
            .allow_pd = 0,
        },
    };
    jpeg_decoder_handle_t handle = nullptr;
    esp_err_t err = jpeg_new_decoder_engine(&eng_cfg, &handle);
    if (err != ESP_OK || !handle) {
        ESP_LOGE(TAG, "jpeg_new_decoder_engine failed: %s", esp_err_to_name(err));
        deinit();
        return false;
    }
    jpgd_handle_ = handle;
    ESP_LOGI(TAG, "HW JPEG ready: canvas=%ux%u (%zuB), scratch=%zuB, in=%zuB",
             canvas_w_, canvas_h_, canvas_bytes_, scratch_alloc_size_, input_alloc_size_);
#else
    canvas_fb_ = static_cast<uint8_t *>(std::calloc(1, canvas_bytes_));
    scratch_alloc_size_ = canvas_bytes_;
    scratch_rgb565_ = static_cast<uint8_t *>(std::calloc(1, scratch_alloc_size_));
    input_alloc_size_ = kMaxInputJpegBytes;
    input_buf_ = static_cast<uint8_t *>(std::calloc(1, input_alloc_size_));
    if (!canvas_fb_ || !scratch_rgb565_ || !input_buf_) {
        deinit();
        return false;
    }
#endif

    initialized_ = true;
    clear(rgb888_to_rgb565(17, 21, 27));
    return true;
}

void BubstalDecoder::deinit()
{
#ifdef ESP_PLATFORM
    if (sw_jpgd_handle_) {
        jpeg_dec_close(static_cast<jpeg_dec_handle_t>(sw_jpgd_handle_));
        sw_jpgd_handle_ = nullptr;
    }
    if (jpgd_handle_) {
        jpeg_del_decoder_engine(static_cast<jpeg_decoder_handle_t>(jpgd_handle_));
        jpgd_handle_ = nullptr;
    }
    if (input_buf_) {
        heap_caps_free(input_buf_);
        input_buf_ = nullptr;
    }
    if (scratch_rgb565_) {
        heap_caps_free(scratch_rgb565_);
        scratch_rgb565_ = nullptr;
    }
    if (canvas_fb_) {
        heap_caps_free(canvas_fb_);
        canvas_fb_ = nullptr;
    }
#else
    std::free(input_buf_);
    input_buf_ = nullptr;
    std::free(scratch_rgb565_);
    scratch_rgb565_ = nullptr;
    std::free(canvas_fb_);
    canvas_fb_ = nullptr;
#endif
    input_alloc_size_ = 0;
    scratch_alloc_size_ = 0;
    canvas_bytes_ = 0;
    canvas_w_ = 0;
    canvas_h_ = 0;
    initialized_ = false;
}

void BubstalDecoder::clear(uint16_t rgb565)
{
    if (!canvas_fb_ || canvas_bytes_ == 0) {
        return;
    }
    uint16_t *px = reinterpret_cast<uint16_t *>(canvas_fb_);
    const size_t count = canvas_bytes_ / 2u;
    for (size_t i = 0; i < count; ++i) {
        px[i] = rgb565;
    }
}

bool BubstalDecoder::decode_and_blit_rect(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                                          const uint8_t *jpeg_data, size_t jpeg_len,
                                          uint32_t *out_decode_us)
{
    if (!initialized_ || !jpeg_data || jpeg_len == 0 || jpeg_len > input_alloc_size_) {
        return false;
    }

#ifdef ESP_PLATFORM
    const int64_t t0 = esp_timer_get_time();

    jpeg_decode_picture_info_t info{};
    esp_err_t err = jpeg_decoder_get_info(jpeg_data, static_cast<uint32_t>(jpeg_len), &info);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "jpeg_decoder_get_info failed: %s (len=%zu)", esp_err_to_name(err), jpeg_len);
        return false;
    }

    if (w == 0) {
        w = static_cast<uint16_t>(info.width);
    }
    if (h == 0) {
        h = static_cast<uint16_t>(info.height);
    }
    if (w == 0 || h == 0 || info.width != w || info.height != h) {
        ESP_LOGW(TAG, "JPEG dimension mismatch: header=%lux%lu expected=%ux%u",
                 static_cast<unsigned long>(info.width), static_cast<unsigned long>(info.height),
                 static_cast<unsigned>(w), static_cast<unsigned>(h));
        return false;
    }
    if (static_cast<uint32_t>(x) + w > canvas_w_ || static_cast<uint32_t>(y) + h > canvas_h_) {
        ESP_LOGW(TAG, "Rect out of canvas bounds: (%u,%u %ux%u) > %ux%u",
                 x, y, w, h, canvas_w_, canvas_h_);
        return false;
    }

    // ESP32-P4 HW JPEG DMA2D uses hb_length=48 for YUV420->RGB565 and stalls if width < 48.
    if (w < 48) {
        return decode_sw_and_blit(x, y, w, h, jpeg_data, jpeg_len, out_decode_us);
    }

    const uint16_t aligned_w = align_up_16(w);
    const uint16_t aligned_h = align_up_16(h);
    if (static_cast<size_t>(aligned_w) * static_cast<size_t>(aligned_h) * 2u > scratch_alloc_size_) {
        ESP_LOGW(TAG, "Scratch buffer too small for %ux%u", aligned_w, aligned_h);
        return false;
    }

    std::memcpy(input_buf_, jpeg_data, jpeg_len);
    // Flush input_buf_ from cache to PSRAM prior to DMA2D read (also done inside jpeg_decoder_process,
    // explicit here for clarity and guaranteed alignment across cache lines).
    (void)esp_cache_msync(input_buf_, input_alloc_size_, ESP_CACHE_MSYNC_FLAG_DIR_C2M);

    const jpeg_decode_cfg_t dec_cfg = {
        .output_format = JPEG_DECODE_OUT_FORMAT_RGB565,
        .rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR,
        .conv_std = JPEG_YUV_RGB_CONV_STD_BT601,
    };
    uint32_t out_size = 0;
    err = jpeg_decoder_process(
        static_cast<jpeg_decoder_handle_t>(jpgd_handle_),
        &dec_cfg,
        input_buf_,
        static_cast<uint32_t>(jpeg_len),
        scratch_rgb565_,
        static_cast<uint32_t>(scratch_alloc_size_),
        &out_size);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "jpeg_decoder_process failed: %s (%ux%u, len=%zu)",
                 esp_err_to_name(err), w, h, jpeg_len);
        if (w <= 64 && h <= 64) {
            return decode_sw_and_blit(x, y, w, h, jpeg_data, jpeg_len, out_decode_us);
        }
        return false;
    }

    if (x == 0 && w == canvas_w_ && aligned_w == canvas_w_) {
        std::memcpy(canvas_fb_ + static_cast<size_t>(y) * canvas_w_ * 2u,
                    scratch_rgb565_,
                    static_cast<size_t>(w) * static_cast<size_t>(h) * 2u);
    } else {
        const size_t row_bytes = static_cast<size_t>(w) * 2u;
        const size_t src_stride = static_cast<size_t>(aligned_w) * 2u;
        const size_t dst_stride = static_cast<size_t>(canvas_w_) * 2u;
        for (uint16_t row = 0; row < h; ++row) {
            std::memcpy(canvas_fb_ + static_cast<size_t>(y + row) * dst_stride + static_cast<size_t>(x) * 2u,
                        scratch_rgb565_ + static_cast<size_t>(row) * src_stride,
                        row_bytes);
        }
    }

    if (out_decode_us) {
        *out_decode_us = static_cast<uint32_t>(esp_timer_get_time() - t0);
    }
    return true;
#else
    if (w == 0) w = canvas_w_;
    if (h == 0) h = canvas_h_;
    if (static_cast<uint32_t>(x) + w > canvas_w_ || static_cast<uint32_t>(y) + h > canvas_h_) {
        return false;
    }
    uint16_t *fb = reinterpret_cast<uint16_t *>(canvas_fb_);
    if (w == canvas_w_ && h == canvas_h_) {
        // Host simulator fallback renders deterministic SMPTE color bars + browser header.
        static const uint16_t kBars[6] = {
            rgb888_to_rgb565(255, 0, 0),
            rgb888_to_rgb565(0, 255, 0),
            rgb888_to_rgb565(0, 0, 255),
            rgb888_to_rgb565(0, 255, 255),
            rgb888_to_rgb565(255, 0, 255),
            rgb888_to_rgb565(255, 255, 0),
        };
        for (uint16_t row = 0; row < h; ++row) {
            for (uint16_t col = 0; col < w; ++col) {
                uint16_t c = rgb888_to_rgb565(22, 29, 39);
                if (row < 56) {
                    c = rgb888_to_rgb565(26, 33, 46);
                } else if (row >= 64 && row <= 220) {
                    const size_t idx = std::min<size_t>(5, (col * 6u) / w);
                    c = kBars[idx];
                }
                fb[static_cast<size_t>(row) * canvas_w_ + col] = c;
            }
        }
    } else {
        const uint16_t border = rgb888_to_rgb565(52, 211, 153);
        const uint16_t fill = rgb888_to_rgb565(16, 85, 58);
        for (uint16_t row = 0; row < h; ++row) {
            for (uint16_t col = 0; col < w; ++col) {
                const bool edge = row < 4 || row >= h - 4 || col < 4 || col >= w - 4;
                fb[static_cast<size_t>(y + row) * canvas_w_ + (x + col)] = edge ? border : fill;
            }
        }
    }
    if (out_decode_us) {
        *out_decode_us = 1850;
    }
    return true;
#endif
}

bool BubstalDecoder::decode_sw_and_blit(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                                          const uint8_t *jpeg_data, size_t jpeg_len,
                                          uint32_t *out_decode_us)
{
#ifdef ESP_PLATFORM
    const int64_t t0 = esp_timer_get_time();
    if (!sw_jpgd_handle_) {
        jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
        config.output_type = LV_COLOR_16_SWAP ? JPEG_PIXEL_FORMAT_RGB565_BE : JPEG_PIXEL_FORMAT_RGB565_LE;
        jpeg_dec_handle_t dec = nullptr;
        if (jpeg_dec_open(&config, &dec) != JPEG_ERR_OK || !dec) {
            ESP_LOGW(TAG, "esp_new_jpeg open failed");
            return false;
        }
        sw_jpgd_handle_ = dec;
    }

    jpeg_dec_io_t io{};
    io.inbuf = const_cast<uint8_t *>(jpeg_data);
    io.inbuf_len = static_cast<int>(jpeg_len);
    jpeg_dec_header_info_t info{};
    int out_len = 0;
    auto dec = static_cast<jpeg_dec_handle_t>(sw_jpgd_handle_);
    if (jpeg_dec_parse_header(dec, &io, &info) != JPEG_ERR_OK ||
        info.width != w || info.height != h ||
        jpeg_dec_get_outbuf_len(dec, &out_len) != JPEG_ERR_OK ||
        out_len <= 0 || static_cast<size_t>(out_len) > scratch_alloc_size_) {
        ESP_LOGW(TAG, "SW JPEG header/size invalid (%ux%u, out=%d)", w, h, out_len);
        return false;
    }

    io.outbuf = scratch_rgb565_;
    if (jpeg_dec_process(dec, &io) != JPEG_ERR_OK) {
        ESP_LOGW(TAG, "SW JPEG decode failed (%ux%u, len=%zu)", w, h, jpeg_len);
        return false;
    }

    const size_t row_bytes = static_cast<size_t>(w) * 2u;
    const size_t dst_stride = static_cast<size_t>(canvas_w_) * 2u;
    for (uint16_t row = 0; row < h; ++row) {
        std::memcpy(canvas_fb_ + static_cast<size_t>(y + row) * dst_stride + static_cast<size_t>(x) * 2u,
                    scratch_rgb565_ + static_cast<size_t>(row) * row_bytes,
                    row_bytes);
    }
    if (out_decode_us) {
        *out_decode_us = static_cast<uint32_t>(esp_timer_get_time() - t0);
    }
    return true;
#else
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    (void)jpeg_data;
    (void)jpeg_len;
    (void)out_decode_us;
    return false;
#endif
}

bool BubstalDecoder::apply_packet(const DeltaPacketView &pkt, DirtyBounds *out_dirty_bounds,
                                  uint32_t *out_decode_us)
{
    if (!initialized_) {
        return false;
    }
    if (out_dirty_bounds) {
        *out_dirty_bounds = DirtyBounds{};
    }
    if (out_decode_us) {
        *out_decode_us = 0;
    }
    if (pkt.frame_type == FrameType::NoopSync || pkt.rect_count == 0) {
        return true;
    }

    uint32_t total_us = 0;
    DirtyBounds bounds{};
    for (uint16_t i = 0; i < pkt.rect_count; ++i) {
        const DeltaRectView &r = pkt.rects[i];
        uint32_t rect_us = 0;
        if (!decode_and_blit_rect(r.x, r.y, r.w, r.h, r.jpeg, r.jpeg_len, &rect_us)) {
            return false;
        }
        total_us += rect_us;
        const uint16_t rx2 = static_cast<uint16_t>(r.x + r.w - 1);
        const uint16_t ry2 = static_cast<uint16_t>(r.y + r.h - 1);
        if (!bounds.any) {
            bounds.any = true;
            bounds.x1 = r.x;
            bounds.y1 = r.y;
            bounds.x2 = rx2;
            bounds.y2 = ry2;
        } else {
            bounds.x1 = std::min(bounds.x1, r.x);
            bounds.y1 = std::min(bounds.y1, r.y);
            bounds.x2 = std::max(bounds.x2, rx2);
            bounds.y2 = std::max(bounds.y2, ry2);
        }
    }

    if (out_dirty_bounds) {
        *out_dirty_bounds = bounds;
    }
    if (out_decode_us) {
        *out_decode_us = total_us;
    }
    return true;
}

} // namespace bubstal
