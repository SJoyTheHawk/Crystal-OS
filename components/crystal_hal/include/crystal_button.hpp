/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

enum class CrystalButtonId : uint8_t { Gpio2 = 2, Gpio3 = 3, Gpio4 = 4, Gpio5 = 5, Gpio21 = 21, Action = Gpio2 };
enum class CrystalButtonEventType : uint8_t {
    Press, Release, Click, LongPress, Rising, Falling, Change, Cancel
};
enum class CrystalButtonCancelReason : uint8_t { None, FocusLost, Restart, Overflow };
using CrystalButtonMask = uint16_t;
constexpr CrystalButtonMask crystal_button_mask(CrystalButtonEventType type)
{ return CrystalButtonMask(1u << static_cast<unsigned>(type)); }
constexpr CrystalButtonMask kCrystalButtonAllEvents = 0xff;

struct CrystalButtonEvent {
    CrystalButtonId button = CrystalButtonId::Gpio2;
    CrystalButtonEventType type = CrystalButtonEventType::Cancel;
    uint32_t timestamp_ms = 0, held_ms = 0;
    bool level = true, pressed = false;
    CrystalButtonCancelReason reason = CrystalButtonCancelReason::None;
    // Routing metadata. Apps should use the fields above.
    uint64_t gesture = 0;
    uint32_t epoch = 0;
};
struct CrystalButtonState {
    bool ready = false, level = true, pressed = false;
    uint64_t gesture = 0;
};

// Pure, allocation-free active-low switch recognizer. Input is sampled by HAL;
// no callbacks, LVGL calls, GPIO configuration or wall-clock dependencies here.
class CrystalButtonRecognizer {
public:
    static constexpr uint32_t kDebounceMs = 30, kLongPressMs = 800;
    struct Batch { std::array<CrystalButtonEvent, 4> events{}; size_t count = 0; };
    CrystalButtonState state() const { return {armed_ && !terminal_, level_, down_, gesture_}; }
    Batch sample(CrystalButtonId button, bool level, uint32_t now, uint32_t epoch, bool restart = false)
    {
        if (terminal_) return {};
        if (restart) { terminal_ = true; return cancel(now, CrystalButtonCancelReason::Restart); }
        if (!armed_) {
            if (!level) release_seen_ = false;
            else if (!release_seen_) { release_seen_ = true; candidate_since_ = now; }
            else if (now - candidate_since_ >= kDebounceMs) {
                armed_ = true; level_ = candidate_ = true;
            }
            return {};
        }
        if (level != candidate_) {
            candidate_ = level; candidate_since_ = now;
            if (!level) candidate_epoch_ = epoch;
        }
        if (candidate_ == level_ || now - candidate_since_ < kDebounceMs) return {};
        level_ = candidate_;
        Batch batch;
        if (!level_) {
            down_ = true; since_ = now; epoch_ = candidate_epoch_; ++gesture_;
            add(batch, button, CrystalButtonEventType::Falling, now);
            add(batch, button, CrystalButtonEventType::Press, now);
            add(batch, button, CrystalButtonEventType::Change, now);
        } else if (down_) {
            down_ = false;
            add(batch, button, CrystalButtonEventType::Rising, now);
            add(batch, button, CrystalButtonEventType::Release, now);
            add(batch, button, CrystalButtonEventType::Change, now);
            // Release's first sample ends the hold, excluding release debounce.
            const uint32_t held = candidate_since_ - since_;
            add(batch, button, held >= kLongPressMs ? CrystalButtonEventType::LongPress :
                CrystalButtonEventType::Click, now);
            for (size_t i = 0; i < batch.count; ++i) batch.events[i].held_ms = held;
        }
        return batch;
    }
    Batch sample(bool level, uint32_t now, uint32_t epoch, bool restart = false)
    { return sample(CrystalButtonId::Gpio2, level, now, epoch, restart); }
    Batch cancel(CrystalButtonId button, uint32_t now, CrystalButtonCancelReason reason)
    {
        Batch batch;
        if (down_) {
            down_ = false;
            add(batch, button, CrystalButtonEventType::Cancel, now);
            batch.events[0].reason = reason;
        }
        armed_ = release_seen_ = false;
        return batch;
    }
    Batch cancel(uint32_t now, CrystalButtonCancelReason reason)
    { return cancel(CrystalButtonId::Gpio2, now, reason); }
private:
    void add(Batch &batch, CrystalButtonId button, CrystalButtonEventType type, uint32_t now) const
    {
        batch.events[batch.count++] = {button, type, now, now - since_,
                                      level_, down_, CrystalButtonCancelReason::None, gesture_, epoch_};
    }
    bool armed_ = false, release_seen_ = false, terminal_ = false;
    bool level_ = true, candidate_ = true, down_ = false;
    uint32_t candidate_since_ = 0, since_ = 0, epoch_ = 0, candidate_epoch_ = 0;
    uint64_t gesture_ = 0;
};
