/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once
#include <stdint.h>
#include <string.h>

// Consecutive failures before a full minute of healthy foreground operation.
// This is a boot-attempt policy, not a wall-clock rolling-window counter.
struct CrystalKioskBootRecord {
    uint32_t magic = 0;
    uint8_t image[32] = {};
    uint32_t failures = 0;
    uint32_t last_reset = 0;
    int64_t last_failure_epoch = 0; // Zero when no valid wall clock is available.
    bool explicit_fault = false;
    bool restricted = false;
};

constexpr uint32_t kCrystalKioskRecordMagic = 0x4b425431;
constexpr uint32_t kCrystalKioskFailureLimit = 3;
constexpr uint32_t kCrystalKioskHealthyMs = 60000;

inline void crystal_kiosk_policy_boot(CrystalKioskBootRecord &record, const uint8_t image[32],
                                     bool cold_boot, bool fault_reset, uint32_t reason, int64_t epoch)
{
    if (record.magic != kCrystalKioskRecordMagic || memcmp(record.image, image, 32) != 0 || cold_boot) {
        record = {};
        record.magic = kCrystalKioskRecordMagic;
        memcpy(record.image, image, 32);
    } else if (fault_reset || record.explicit_fault) {
        if (record.failures < kCrystalKioskFailureLimit) ++record.failures;
        record.last_failure_epoch = epoch;
    }
    record.last_reset = reason;
    record.explicit_fault = false;
    if (record.failures >= kCrystalKioskFailureLimit) record.restricted = true;
}

inline bool crystal_kiosk_policy_healthy(CrystalKioskBootRecord &record, uint32_t elapsed_ms)
{
    if (record.restricted || elapsed_ms < kCrystalKioskHealthyMs) return false;
    record.failures = 0;
    record.explicit_fault = false;
    return true;
}
