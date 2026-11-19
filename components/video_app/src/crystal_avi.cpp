/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "crystal_avi.hpp"
#include <cstring>
#include <new>
#include <sys/stat.h>
#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif
namespace {
uint32_t le32(const uint8_t *p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
bool tag(const uint8_t *p, const char *s) { return !std::memcmp(p, s, 4); }
}
void CrystalAvi::close() {
    if (file_) std::fclose(file_);
    file_ = nullptr; memory_ = nullptr; size_ = 0; frames_.clear();
    width_ = height_ = stream_count_ = video_stream_ = chunks_ = frame_us_ = 0; video_ = false;
}
bool CrystalAvi::read(uint32_t offset, void *out, size_t size) {
    if (offset > size_ || size > size_ - offset) return false;
    if (memory_) { std::memcpy(out, memory_ + offset, size); return true; }
    return file_ && std::fseek(file_, offset, SEEK_SET) == 0 && std::fread(out, 1, size, file_) == size;
}
bool CrystalAvi::open(const char *path, const std::atomic<bool> &cancel) {
    close();
    file_ = std::fopen(path, "rb");
    if (!file_) return fail("Cannot open video");
    struct stat info{};
    if (fstat(fileno(file_), &info) || !S_ISREG(info.st_mode) || info.st_size < 12 || info.st_size > 256 * 1024 * 1024)
        return fail("Video must be a regular file, at most 256 MiB");
    size_ = info.st_size;
    return parse(cancel);
}
bool CrystalAvi::open_memory(const uint8_t *data, size_t size, const std::atomic<bool> &cancel) {
    close(); memory_ = data; size_ = size;
    if (!data || size < 12 || size > 256 * 1024 * 1024) return fail("Invalid video size");
    return parse(cancel);
}
bool CrystalAvi::parse(const std::atomic<bool> &cancel) {
    uint8_t header[12];
    if (!read(0, header, sizeof(header)) || !tag(header, "RIFF") || !tag(header + 8, "AVI ")) return fail("Expected classic MJPEG AVI");
    const uint64_t end = uint64_t(le32(header + 4)) + 8;
    if (end != size_ || end < 12) return fail("Truncated or multipart AVI is unsupported");
    if (!chunks(12, end, 0, false, false, cancel)) return false;
    if (!video_ || frames_.empty() || !width_ || !height_ || !frame_us_) return fail("AVI has no playable MJPEG stream");
    error_ = ""; return true;
}
bool CrystalAvi::chunks(uint32_t first, uint32_t end, unsigned depth, bool movie, bool header, const std::atomic<bool> &cancel) {
    if (depth > 8) return fail("AVI nesting limit exceeded");
    for (uint64_t position = first; position < end;) {
        if (cancel.load()) return fail("Cancelled");
        if (++chunks_ > 100000) return fail("AVI chunk limit exceeded");
#ifdef ESP_PLATFORM
        if ((chunks_ & 63) == 0) vTaskDelay(1);
#endif
        uint8_t chunk[12]{};
        if (end - position < 8 || !read(position, chunk, 8)) return fail("Truncated AVI chunk");
        const uint32_t length = le32(chunk + 4);
        const uint64_t data = position + 8, next = data + length + (length & 1);
        if (next > end) return fail("AVI chunk extends beyond its container");
        if (tag(chunk, "LIST")) {
            if (length < 4 || !read(data, chunk + 8, 4)) return fail("Invalid AVI list");
            if (tag(chunk + 8, "strl")) {
                if (!header || stream_count_ >= 16) return fail("Invalid AVI stream list");
                uint8_t stream[64]{};
                if (length < 68 || !read(data + 4, stream, 64) || !tag(stream, "strh") || le32(stream + 4) < 56)
                    return fail("AVI stream header missing");
                if (tag(stream + 8, "vids")) {
                    if (video_ || (!tag(stream + 12, "MJPG") && !tag(stream + 12, "mjpg"))) return fail("Only one MJPEG video stream is supported");
                    const uint32_t scale = le32(stream + 28), rate = le32(stream + 32);
                    if (!scale || !rate) return fail("Invalid AVI frame rate");
                    const uint64_t interval = uint64_t(scale) * 1000000 / rate;
                    if (interval < 33333 || interval > 1000000) return fail("Supported frame rate: 1-30 fps");
                    frame_us_ = interval; video_ = true; video_stream_ = stream_count_;
                    // Locate BITMAPINFOHEADER without assuming extra stream chunks are absent.
                    bool format_found = false;
                    for (uint64_t p = data + 4; p + 8 <= data + length;) {
                        if (cancel.load()) return fail("Cancelled");
                        if (++chunks_ > 100000) return fail("AVI chunk limit exceeded");
#ifdef ESP_PLATFORM
                        if ((chunks_ & 63) == 0) vTaskDelay(1);
#endif
                        uint8_t format[48]{};
                        if (!read(p, format, 8)) return fail("Cannot read AVI format");
                        const uint32_t n = le32(format + 4);
                        const uint64_t following = p + 8 + n + (n & 1);
                        if (following > data + length) return fail("Invalid stream chunk");
                        if (tag(format, "strf")) {
                            if (n < 40 || !read(p + 8, format + 8, 40) || le32(format + 8) < 40 ||
                                (!tag(format + 24, "MJPG") && !tag(format + 24, "mjpg"))) return fail("Unsupported AVI video format");
                            width_ = le32(format + 12); height_ = le32(format + 16); format_found = true;
                            if (!width_ || !height_ || width_ > 720 || height_ > 720) return fail("Video dimensions must be at most 720 x 720");
                        }
                        p = following;
                    }
                    if (!format_found) return fail("AVI bitmap format missing");
                }
                ++stream_count_;
            } else if (tag(chunk + 8, "hdrl") || tag(chunk + 8, "movi") || tag(chunk + 8, "rec ")) {
                if (tag(chunk + 8, "movi") && !video_) return fail("AVI header must precede video");
                if (!chunks(data + 4, data + length, depth + 1, movie || tag(chunk + 8, "movi"), header || tag(chunk + 8, "hdrl"), cancel)) return false;
            }
        } else if (movie && chunk[0] >= '0' && chunk[0] <= '9' && chunk[1] >= '0' && chunk[1] <= '9' && chunk[2] == 'd' && (chunk[3] == 'c' || chunk[3] == 'b')) {
            const unsigned stream = (chunk[0] - '0') * 10 + chunk[1] - '0';
            if (stream == video_stream_) {
                if (length == 0 || length > kMaxFrame || frames_.size() >= 18000) return fail("Video exceeds frame size/count budget");
                uint8_t soi[2];
                if (length < 2 || !read(data, soi, 2) || soi[0] != 0xff || soi[1] != 0xd8) return fail("AVI frame is not JPEG");
                try { frames_.push_back({static_cast<uint32_t>(data), length}); }
                catch (const std::bad_alloc &) { return fail("Not enough memory for video index"); }
            }
        }
        position = next;
    }
    return true;
}
bool CrystalAvi::read_frame(size_t index, uint8_t *out, size_t capacity) {
    if (index >= frames_.size() || frames_[index].size > capacity) return false;
    return read(frames_[index].offset, out, frames_[index].size);
}
