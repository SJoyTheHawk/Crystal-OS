#!/usr/bin/env python3
"""Run production RTC adapters and clock setup with retained/cold clock doubles.

This checks backend selection and readiness; it does not simulate VBAT circuitry
or prove that a particular reset preserves the ESP32's RTC power domain.
"""
from pathlib import Path
import subprocess
import tempfile

from test_backend_idle import function

ROOT = Path(__file__).resolve().parents[1]
STUBS = r'''
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/time.h>
#include <vector>
#include "crystal_hal.hpp"

static time_t native_time;
static int native_subseconds = 654321, clock_writes, bus_requests, rtc_writes;
static bool clock_failure, bus_available = true, i2c_failure;
static uint8_t registers[256];
static std::vector<std::string> logs;
static void log_message(const char *, const char *message) { logs.emplace_back(message); }
#define ESP_LOGI(...) log_message(__VA_ARGS__)
#define ESP_LOGW(...) log_message(__VA_ARGS__)
static const char *TAG = "test";
static time_t test_time(time_t *out) { if (out) *out = native_time; return native_time; }
static int test_settimeofday(const timeval *tv, const void *) {
    ++clock_writes;
    if (clock_failure) return -1;
    native_time = tv->tv_sec;
    native_subseconds = tv->tv_usec;
    return 0;
}
#define time test_time
#define settimeofday test_settimeofday

using i2c_master_bus_handle_t = void *;
using i2c_master_dev_handle_t = void *;
struct i2c_device_config_t { int dev_addr_length; uint8_t device_address; int scl_speed_hz; };
enum { ESP_OK = 0, I2C_ADDR_BIT_LEN_7 = 7 };
static i2c_master_bus_handle_t bsp_i2c_get_handle() {
    ++bus_requests;
    return bus_available ? registers : nullptr;
}
static int i2c_master_bus_add_device(i2c_master_bus_handle_t bus,
        const i2c_device_config_t *config, i2c_master_dev_handle_t *out) {
    assert(bus && config->device_address == 0x51 && config->scl_speed_hz == 400000);
    *out = bus;
    return ESP_OK;
}
static int i2c_master_transmit_receive(i2c_master_dev_handle_t device,
        const uint8_t *reg, size_t reg_size, uint8_t *data, size_t size, int) {
    assert(device && reg_size == 1);
    if (i2c_failure) return -1;
    memcpy(data, registers + *reg, size);
    return ESP_OK;
}
static int i2c_master_transmit(i2c_master_dev_handle_t device,
        const uint8_t *data, size_t size, int) {
    assert(device && size == 8);
    ++rtc_writes;
    if (i2c_failure) return -1;
    memcpy(registers + data[0], data + 1, size - 1);
    return ESP_OK;
}

static std::atomic_bool s_time_valid{false}, s_sntp_sync_started{false};
static std::atomic_uint32_t s_time_revision{0};
static std::atomic<int64_t> s_timer_deadline_us{0}, s_timer_end_at{0};
static int64_t monotonic_us;
static int64_t esp_timer_get_time() { return monotonic_us; }
static int32_t last_sync;
static void store_value(const char *, int32_t value) { last_sync = value; }
static std::string saved_timezone = "HKT-8";
class Storage final : public IStorage {
    bool get(const char *key, void *out, size_t *length) override {
        assert(strcmp(key, "timezone") == 0 && *length >= saved_timezone.size());
        memcpy(out, saved_timezone.data(), saved_timezone.size());
        *length = saved_timezone.size();
        return true;
    }
    bool set(const char *, const void *, size_t) override { return false; }
    bool erase(const char *) override { return false; }
} storage;
'''

CHECKS = r'''
static void restart_os() {
    // Reset OS-owned readiness while leaving the IDF clock double running.
    s_time_valid = false;
    s_time_revision = 0;
    logs.clear();
    clock_writes = 0;
    bus_requests = 0;
    crystal_time_init();
}
int main() {
    tm value{};
    assert(!s_rtc.read(nullptr) && !s_rtc.write(nullptr));
    native_time = 0;
#if CONFIG_IDF_TARGET_ESP32P4
    // Native P4 time must work before display/touch creates an I2C bus.
    bus_available = false;
    assert(!s_rtc.read(&value));
    restart_os();
    assert(!s_time_valid && s_time_revision == 0 && bus_requests == 0);
#else
    // S3 still restores the external calendar when its system clock is unset.
    registers[4] = 0x15; registers[5] = 0x30; registers[6] = 0x10;
    registers[7] = 0x21; registers[8] = 0x06; registers[9] = 0x11; registers[10] = 0x26;
    restart_os();
    assert(s_time_valid && s_time_revision == 1 && clock_writes == 1 && bus_requests == 1);
    assert(s_rtc.read(&value) && value.tm_year == 126 && value.tm_mon == 10 && value.tm_mday == 21);
    registers[4] |= 0x80; // Oscillator-stop flag means the saved calendar is untrusted.
    native_time = 0;
    restart_os();
    assert(!s_time_valid && clock_writes == 0);
    registers[4] &= 0x7f;
#endif

    // A retained epoch takes priority, including subseconds and a DST overlap.
    // No external RTC or network is needed to make apps see clock readiness.
    for (const char *zone : {"HKT-8", "UTC0", "EST5EDT,M3.2.0/2,M11.1.0/2"}) {
        saved_timezone = zone;
        for (time_t epoch : {time_t(1577836800), time_t(1793511000), time_t(1793514600)}) {
            native_time = epoch;
            native_subseconds = 654321;
            restart_os();
            assert(s_time_valid && s_time_revision == 1);
            assert(native_time == epoch && native_subseconds == 654321);
            assert(clock_writes == 0 && bus_requests == 0 && last_sync == 0);
        }
    }

    // Manual time must survive a simulated restart without SNTP.
    saved_timezone = "HKT-8";
    native_time = 0;
    restart_os();
    value = {};
    value.tm_year = 126; value.tm_mon = 10; value.tm_mday = 21;
    value.tm_hour = 12; value.tm_min = 34; value.tm_sec = 56;
    assert(crystal_time_set(&value));
    assert(s_time_valid && native_time > 1577836800);
#if CONFIG_IDF_TARGET_ESP32P4
    assert(bus_requests == 0 && rtc_writes == 0);
#else
    assert(registers[4] == 0x56 && registers[5] == 0x34 && registers[6] == 0x12);
#endif
    native_time += 90;
    const time_t advanced = native_time;
    restart_os();
    assert(s_time_valid && native_time == advanced && clock_writes == 0);
    value.tm_mon = 12;
    assert(!crystal_time_set(&value) && native_time == advanced);
    value.tm_mon = 10;
    s_time_valid = false;
    clock_failure = true;
    assert(!crystal_time_set(&value) && !s_time_valid);
    clock_failure = false;

    // SNTP succeeds independently of an RTC-write failure; the log must say so.
    timeval synced{}; synced.tv_sec = advanced + 10;
    native_time = synced.tv_sec; // IDF sets native time before invoking its callback.
    logs.clear();
    monotonic_us = 1000000;
    s_timer_deadline_us = 6500000;
    sntp_synced(&synced);
    assert(s_time_valid && last_sync == synced.tv_sec);
    assert(s_timer_deadline_us == 0 && s_timer_end_at == synced.tv_sec + 6);
    assert(logs.back() == "SNTP synchronized system clock and RTC");
    logs.clear();
    s_time_valid = false;
    clock_failure = i2c_failure = true;
    sntp_synced(&synced);
    assert(s_time_valid && logs.back() == "SNTP synchronized system clock; RTC update failed");
#if CONFIG_IDF_TARGET_ESP32P4
    assert(bus_requests == 0 && rtc_writes == 0);
#endif
    printf("PASS (%s): RTC backend, retained/cold boot readiness, timezone/DST, manual time, SNTP and RTC failure reporting\n",
           CONFIG_IDF_TARGET_ESP32P4 ? "P4" : "S3");
}
'''


def main():
    hal = (ROOT / "components/crystal_hal/src/crystal_hal.cpp").read_text()
    core = (ROOT / "components/crystal_core/src/crystal_core.cpp").read_text()
    adapters = hal[hal.index("#if CONFIG_IDF_TARGET_ESP32P4\n// The P4 factory board"):
                   hal.index("class DeviceTouch final")]
    instances = hal[hal.index("DeviceBrightness s_brightness;") + len("DeviceBrightness s_brightness;"):
                    hal.index("esp_codec_dev_handle_t s_speaker")]
    services = "\nstatic CrystalHal services{nullptr, &s_rtc, nullptr, &storage, nullptr, nullptr, nullptr};\nCrystalHal &hal() { return services; }\n"
    selected = "\n".join(function(core, signature) for signature in (
        "void crystal_time_init()", "bool crystal_time_set(const struct tm *local_time)",
        "void sntp_synced(struct timeval *tv)\n{"))
    with tempfile.TemporaryDirectory(prefix="crystal-time-") as directory:
        path = Path(directory)
        source = path / "check.cpp"
        source.write_text(STUBS + adapters + instances + services + selected + CHECKS)
        for target in (0, 1):
            binary = path / f"check-{target}"
            subprocess.run([
                "c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                "-Wno-unused-function", "-fsanitize=address,undefined",
                f"-DCONFIG_IDF_TARGET_ESP32P4={target}",
                "-I", str(ROOT / "components/crystal_hal/include"),
                str(source), "-o", str(binary),
            ], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
