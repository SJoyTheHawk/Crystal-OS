/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <vector>

// Single-stream classic RIFF AVI / MJPEG. Audio chunks are skipped.
// OpenDML, MP4 and other codecs are rejected, never guessed from an extension.
class CrystalAvi {
public:
    ~CrystalAvi() { close(); }
    bool open(const char *path, const std::atomic<bool> &cancel);
    bool open_memory(const uint8_t *data, size_t size, const std::atomic<bool> &cancel);
    void close();
    bool read_frame(size_t frame, uint8_t *out, size_t capacity);
    size_t frame_size(size_t frame) const { return frame < frames_.size() ? frames_[frame].size : 0; }
    size_t frame_count() const { return frames_.size(); }
    unsigned width() const { return width_; }
    unsigned height() const { return height_; }
    uint32_t frame_us() const { return frame_us_; }
    const char *error() const { return error_; }
    static constexpr size_t kMaxFrame = 512 * 1024;
private:
    struct Frame { uint32_t offset, size; };
    bool parse(const std::atomic<bool> &cancel);
    bool chunks(uint32_t first, uint32_t end, unsigned depth, bool movie, bool header, const std::atomic<bool> &cancel);
    bool read(uint32_t offset, void *out, size_t size);
    bool fail(const char *message) { error_ = message; return false; }
    FILE *file_ = nullptr;
    const uint8_t *memory_ = nullptr;
    size_t size_ = 0;
    std::vector<Frame> frames_;
    uint32_t frame_us_ = 0;
    unsigned width_ = 0, height_ = 0, stream_count_ = 0, video_stream_ = 0;
    bool video_ = false;
    unsigned chunks_ = 0;
    const char *error_ = "No video loaded";
};
