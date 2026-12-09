/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once
#include <mutex>
#include "crystal_button.hpp"

// One producer (GPIO task), one consumer (UI). A complete edge/gesture batch
// is published under one short lock; no app code runs while holding it.
class CrystalButtonStream {
public:
    static constexpr size_t kCapacity = 32;
    void sample(CrystalButtonId button, bool level, uint32_t now, uint32_t epoch, bool restart)
    {
        const size_t index = static_cast<uint8_t>(button);
        if (index >= recognizers_.size()) return;
        std::lock_guard<std::mutex> lock(mutex_);
        auto batch = recognizers_[index].sample(button, level, now, epoch, restart);
        if (batch.count > kCapacity - count_) {
            // Drop the entire backlog and current gesture. Never synthesize a
            // click from an incomplete sequence, or replay it to a later app.
            head_ = count_ = 0;
            (void)recognizers_[index].cancel(button, now, CrystalButtonCancelReason::Overflow);
            CrystalButtonEvent event;
            event.timestamp_ms = now; event.epoch = epoch;
            event.reason = CrystalButtonCancelReason::Overflow;
            queue_[count_++] = event;
            return;
        }
        for (size_t i = 0; i < batch.count; ++i) {
            queue_[(head_ + count_) % kCapacity] = batch.events[i]; ++count_;
        }
    }
    void sample(bool level, uint32_t now, uint32_t epoch, bool restart)
    { sample(CrystalButtonId::Gpio2, level, now, epoch, restart); }
    bool poll(CrystalButtonEvent *out)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!out || !count_) return false;
        *out = queue_[head_]; head_ = (head_ + 1) % kCapacity; --count_; return true;
    }
    CrystalButtonState state(CrystalButtonId button)
    {
        const size_t index = static_cast<uint8_t>(button);
        std::lock_guard<std::mutex> lock(mutex_);
        return index < recognizers_.size() ? recognizers_[index].state() : CrystalButtonState{};
    }
    CrystalButtonState state() { return state(CrystalButtonId::Gpio2); }
private:
    std::mutex mutex_;
    std::array<CrystalButtonRecognizer, 22> recognizers_{};
    std::array<CrystalButtonEvent, kCapacity> queue_{};
    size_t head_ = 0, count_ = 0;
};
