/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once
#include <stdint.h>

// Monotonic milliseconds; independent of wall-clock adjustments and polling rate.
class CrystalRestartHold {
public:
    static constexpr int32_t kInactive = -1;
    static constexpr uint32_t kHoldMs = 5000;
    static constexpr uint32_t kDebounceMs = 30;

    int32_t sample(bool pressed, uint32_t now)
    {
        if (phase_ == Phase::Complete) return 0;
        // Require a stable release after boot, preventing a restart loop if
        // the user continues holding the switch through a software restart.
        if (phase_ == Phase::WaitRelease) {
            if (pressed) {
                release_seen_ = false;
            } else if (!release_seen_) {
                release_seen_ = true;
                since_ = now;
            } else if (now - since_ >= kDebounceMs) {
                phase_ = Phase::Idle;
            }
            return kInactive;
        }
        // Release wins over the deadline on the same sample.
        if (!pressed) {
            phase_ = Phase::Idle;
            return kInactive;
        }
        if (phase_ == Phase::Idle) {
            phase_ = Phase::Debounce;
            since_ = now;
            return kInactive;
        }
        if (phase_ == Phase::Debounce) {
            if (now - since_ < kDebounceMs) return kInactive;
            phase_ = Phase::Counting;
            since_ = now;
        }
        const uint32_t elapsed = now - since_;
        if (elapsed >= kHoldMs) {
            phase_ = Phase::Complete;
            return 0;
        }
        return static_cast<int32_t>(kHoldMs - elapsed);
    }

private:
    enum class Phase { WaitRelease, Idle, Debounce, Counting, Complete };
    Phase phase_ = Phase::WaitRelease;
    uint32_t since_ = 0;
    bool release_seen_ = false;
};
