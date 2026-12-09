/*
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */

#include "crystal_hal.hpp"
#include "crystal_brightness_policy.hpp"
#include "crystal_restart_hold.hpp"
#include "crystal_button_stream.hpp"
#include "crystal_network.h"
#include "crystal_ethernet.hpp"

#include <string.h>
#include <stdio.h>
#include <sys/time.h>
#include <time.h>
#include <mutex>
#include <atomic>

#include "esp_app_desc.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_spiffs.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "bsp/display.h"
#if CONFIG_IDF_TARGET_ESP32P4
#include "bsp/esp32_p4_wifi6_touch_lcd_4b.h"
#else
#include "bsp/esp32_s3_touch_lcd_4b.h"
#endif
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "nvs.h"
#include "lwip/netdb.h"
#include "lwip/sockets.h"

#include <math.h>

namespace {

#if CONFIG_IDF_TARGET_ESP32P4
constexpr uint8_t kBrightnessMax = 100;
constexpr uint8_t kBrightnessScaleVersion = 1;
#else
constexpr uint8_t kBrightnessMax = 95;
#endif
constexpr int kVolumeMax = 100;
constexpr const char *kStorageNamespace = "crystal";
constexpr const char *kWifiEnabledKey = "wifi_enabled";
constexpr const char *kDhcpKey = "net.dhcp";
constexpr uint8_t kAxp2101Address = 0x34;
#if CONFIG_IDF_TARGET_ESP32P4
constexpr uint32_t kAlarmSampleRate = BSP_AUDIO_SAMPLE_RATE_HZ;
#else
constexpr uint32_t kAlarmSampleRate = 22050;
#endif
constexpr float kPi = 3.14159265358979323846f;
// The board BSP allocates I2S DMA buffers from internal memory and asserts on
// failure. Leave enough contiguous internal heap for TLS and LVGL callers
// before attempting lazy audio initialization.
constexpr size_t kAudioInitMinInternalFree = 20U * 1024U;
constexpr size_t kAudioInitMinInternalBlock = 12U * 1024U;
static const char *TAG = "crystal_hal";
crystal_hal_button_callback_t s_button_callback = nullptr;
constexpr size_t kWifiMaxNetworks = 20;
// P4: separate active-low switch from P3 pin 7 (GPIO2) to pin 4 (GND).
// GPIO35 remains assigned to Ethernet; ESP_EN is never driven here.
#if CONFIG_IDF_TARGET_ESP32P4
constexpr gpio_num_t kResetButtonGpio = GPIO_NUM_2;
constexpr uint32_t kResetPollMs = 10;
constexpr gpio_num_t kP3ButtonGpios[] = {GPIO_NUM_2, GPIO_NUM_3, GPIO_NUM_4, GPIO_NUM_5, GPIO_NUM_21};
std::atomic<int32_t> s_restart_hold_remaining{CrystalRestartHold::kInactive};
CrystalButtonStream s_button_stream;
std::atomic<bool> s_button_available{false};
std::atomic<uint32_t> s_button_epoch{0};
#else
// Preserve the S3's existing active-low BOOT button behavior.
constexpr gpio_num_t kResetButtonGpio = GPIO_NUM_0;
constexpr uint32_t kResetPollMs = 100;
#endif
constexpr uint32_t kResetHoldMs = CrystalRestartHold::kHoldMs;
// This buffer is used by the esp_event task; keep it out of that task's stack.
wifi_ap_record_t s_wifi_records[kWifiMaxNetworks] = {};

class DeviceBrightness final : public IBrightness {
public:
    void set(uint8_t pct) override
    {
        if (pct > kBrightnessMax) {
            pct = kBrightnessMax;
        }
        ESP_LOGI(TAG, "Brightness HAL value: %u%%", static_cast<unsigned>(pct));
        const esp_err_t err = bsp_display_brightness_set(pct);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Brightness HAL update failed: %s", esp_err_to_name(err));
        }
        pct_ = pct;
    }

    uint8_t get() const override
    {
        return pct_;
    }

    void restore_cached(uint8_t pct)
    {
        pct_ = pct > kBrightnessMax ? kBrightnessMax : pct;
    }

private:
    uint8_t pct_ = kBrightnessMax;
};

class DeviceStorage final : public IStorage {
public:
    bool get(const char *key, void *value, size_t *length) override
    {
        if (key == nullptr || value == nullptr || length == nullptr) {
            return false;
        }

        nvs_handle_t handle;
        if (nvs_open(kStorageNamespace, NVS_READONLY, &handle) != ESP_OK) {
            return false;
        }
        const esp_err_t err = nvs_get_blob(handle, key, value, length);
        nvs_close(handle);
        return err == ESP_OK;
    }

    bool set(const char *key, const void *value, size_t length) override
    {
        if (key == nullptr || (value == nullptr && length != 0)) {
            return false;
        }

        nvs_handle_t handle;
        if (nvs_open(kStorageNamespace, NVS_READWRITE, &handle) != ESP_OK) {
            ESP_LOGE(TAG, "NVS set key=%s open failed", key);
            return false;
        }

        esp_err_t err = nvs_set_blob(handle, key, value, length);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        // Preserve the settings write contract: small values must read back
        // exactly. Larger package blobs rely on the successful NVS commit.
        uint8_t verified[32] = {};
        bool readback_ok = err == ESP_OK;
        if (readback_ok && length <= sizeof(verified)) {
            size_t verified_length = sizeof(verified);
            readback_ok = nvs_get_blob(handle, key, verified, &verified_length) == ESP_OK &&
                          verified_length == length &&
                          (length == 0 || memcmp(verified, value, length) == 0);
        }
        nvs_close(handle);
        if (err != ESP_OK) ESP_LOGE(TAG, "NVS set key=%s failed: %s", key, esp_err_to_name(err));
        else if (!readback_ok) ESP_LOGE(TAG, "NVS set key=%s readback failed", key);
        return err == ESP_OK && readback_ok;
    }

    bool erase(const char *key) override
    {
        if (key == nullptr) {
            return false;
        }

        nvs_handle_t handle;
        if (nvs_open(kStorageNamespace, NVS_READWRITE, &handle) != ESP_OK) {
            return false;
        }
        esp_err_t err = nvs_erase_key(handle, key);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
        nvs_close(handle);
        return err == ESP_OK;
    }
};

DeviceStorage s_storage;

#if CONFIG_IDF_TARGET_ESP32P4
// The P4 factory board connects its RTC battery header to the SoC's VBAT pin.
// ESP-IDF owns the internal RTC timer and retained epoch through POSIX time;
// this board does not have the S3's I2C PCF85063 at 0x51.
class SystemRtc final : public IRtc {
public:
    bool read(struct tm *out) override
    {
        if (out == nullptr) {
            return false;
        }
        time_t now = ::time(nullptr);
        return now >= 1577836800 && localtime_r(&now, out) != nullptr;
    }

    bool write(const struct tm *in) override
    {
        if (in == nullptr) {
            return false;
        }
        struct tm copy = *in;
        const time_t epoch = mktime(&copy);
        if (epoch < 1577836800) {
            return false;
        }
        struct timeval tv = {};
        tv.tv_sec = epoch;
        return settimeofday(&tv, nullptr) == 0;
    }
};
#else
constexpr uint8_t kRtcAddress = 0x51;
static uint8_t bcd_to_bin(uint8_t value) { return static_cast<uint8_t>((value >> 4) * 10 + (value & 0x0f)); }
static uint8_t bin_to_bcd(uint8_t value) { return static_cast<uint8_t>((value / 10) << 4 | (value % 10)); }

class Pcf85063Rtc final : public IRtc {
public:
    bool read(struct tm *out) override
    {
        if (out == nullptr || !ensure_device()) return false;
        uint8_t reg = 0x04, data[7] = {};
        if (i2c_master_transmit_receive(device_, &reg, 1, data, sizeof(data), 100) != ESP_OK) return false;
        if ((data[0] & 0x80) != 0) return false;
        out->tm_sec = bcd_to_bin(data[0] & 0x7f);
        out->tm_min = bcd_to_bin(data[1] & 0x7f);
        out->tm_hour = bcd_to_bin(data[2] & 0x3f);
        out->tm_mday = bcd_to_bin(data[3] & 0x3f);
        out->tm_wday = bcd_to_bin(data[4] & 0x07);
        out->tm_mon = bcd_to_bin(data[5] & 0x1f) - 1;
        out->tm_year = 100 + bcd_to_bin(data[6]);
        out->tm_isdst = -1;
        return out->tm_sec <= 59 && out->tm_min <= 59 && out->tm_hour <= 23 &&
               out->tm_mday >= 1 && out->tm_mday <= 31 && out->tm_mon >= 0 && out->tm_mon <= 11;
    }

    bool write(const struct tm *in) override
    {
        if (in == nullptr || !ensure_device()) return false;
        uint8_t data[8] = {0x04, bin_to_bcd(in->tm_sec), bin_to_bcd(in->tm_min), bin_to_bcd(in->tm_hour),
                           bin_to_bcd(in->tm_mday), bin_to_bcd(in->tm_wday), bin_to_bcd(in->tm_mon + 1),
                           bin_to_bcd(in->tm_year % 100)};
        return i2c_master_transmit(device_, data, sizeof(data), 100) == ESP_OK;
    }

private:
    bool ensure_device()
    {
        if (device_ != nullptr) return true;
        i2c_master_bus_handle_t bus = bsp_i2c_get_handle();
        if (bus == nullptr) return false;
        i2c_device_config_t config = {};
        config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        config.device_address = kRtcAddress;
        config.scl_speed_hz = 400000;
        return i2c_master_bus_add_device(bus, &config, &device_) == ESP_OK;
    }
    i2c_master_dev_handle_t device_ = nullptr;
};
#endif

class DeviceTouch final : public ITouchRaw {
public:
    bool read(Point *out) override
    {
        if (out == nullptr || indev_ == nullptr) return false;
        lv_indev_data_t data = {};
        _lv_indev_read(indev_, &data);
        out->x = data.point.x;
        out->y = data.point.y;
        out->pressed = data.state == LV_INDEV_STATE_PRESSED;
        return true;
    }
    void bind(void *indev) { indev_ = static_cast<lv_indev_t *>(indev); }
private:
    lv_indev_t *indev_ = nullptr;
};

class DeviceWifi final : public IWifi {
public:
    void set_event_callback(EventCallback callback, void *context) override
    {
        callback_ = callback;
        callback_context_ = context;
    }

    void start() override
    {
        std::lock_guard<std::recursive_mutex> lock(state_mutex_);
        if (started_) {
            return;
        }

        const esp_err_t netif_err = esp_netif_init();
        if (netif_err != ESP_OK && netif_err != ESP_ERR_INVALID_STATE) {
            return;
        }
        const esp_err_t event_err = esp_event_loop_create_default();
        if (event_err != ESP_OK && event_err != ESP_ERR_INVALID_STATE) {
            return;
        }
        netif_ = esp_netif_create_default_wifi_sta();
        if (netif_ == nullptr) {
            return;
        }

        wifi_init_config_t init_config = WIFI_INIT_CONFIG_DEFAULT();
        ESP_LOGI(TAG, "WiFi init: internal=%u largest_internal=%u dma=%u largest_dma=%u static_rx=%d static_tx=%d",
                 static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                 static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
                 init_config.static_rx_buf_num, init_config.static_tx_buf_num);
        const esp_err_t init_err = esp_wifi_init(&init_config);
        if (init_err != ESP_OK) {
            ESP_LOGE(TAG, "WiFi initialization failed: %s; internal=%u largest_dma=%u",
                     esp_err_to_name(init_err),
                     static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                     static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)));
            esp_netif_destroy_default_wifi(netif_);
            netif_ = nullptr;
            notify(ConnectFailed);
            return;
        }
        const esp_err_t mode_err = esp_wifi_set_mode(WIFI_MODE_STA);
        if (mode_err != ESP_OK) {
            ESP_LOGE(TAG, "WiFi station mode failed: %s", esp_err_to_name(mode_err));
            (void)esp_wifi_deinit();
            esp_netif_destroy_default_wifi(netif_);
            netif_ = nullptr;
            notify(ConnectFailed);
            return;
        }
        ESP_LOGI(TAG, "WiFi initialized: internal=%u largest_internal=%u",
                 static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                 static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)));
        // Keep the default driver stream quiet. Developer Tools can temporarily
        // enable it; HAL connection failures are always logged separately.
        esp_log_level_set("wifi", ESP_LOG_ERROR);
        (void)esp_wifi_set_storage(WIFI_STORAGE_FLASH);
        (void)esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &DeviceWifi::event_handler, this);
        (void)esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &DeviceWifi::event_handler, this);
        (void)esp_event_handler_register(IP_EVENT, IP_EVENT_STA_LOST_IP, &DeviceWifi::event_handler, this);
        enabled_ = read_enabled();
        apply_stored_ip_config();
        (void)set_hostname("crystal");
        wifi_config_t saved_config = {};
        const bool have_saved = esp_wifi_get_config(WIFI_IF_STA, &saved_config) == ESP_OK &&
                                saved_config.sta.ssid[0] != 0;
        if (have_saved) {
            // The config comes back from flash and may have been written by an
            // older build with a too-strict threshold, or pinned to a channel and
            // BSSID the AP has since moved off. Reset the routing fields so the
            // connect attempt does a full scan under a sane security floor.
            saved_config.sta.threshold.authmode =
                saved_config.sta.password[0] == '\0' ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
            saved_config.sta.bssid_set = false;
            saved_config.sta.channel = 0;
            saved_config.sta.pmf_cfg.capable = true;
            saved_config.sta.pmf_cfg.required = false;
            (void)esp_wifi_set_config(WIFI_IF_STA, &saved_config);
        }
        // Arm the deferred connect before starting: WIFI_EVENT_STA_START can be
        // dispatched from inside esp_wifi_start().
        started_ = true;
        pending_connect_ = enabled_ && have_saved;
        if (enabled_ && esp_wifi_start() != ESP_OK) {
            pending_connect_ = false;
            started_ = false;
            return;
        }
        if (have_saved) {
            strlcpy(last_ssid_, reinterpret_cast<const char *>(saved_config.sta.ssid), sizeof(last_ssid_));
            notify(enabled_ ? Connecting : Disconnected);
        } else {
            // Notify the UI so the tile reflects either enabled/disconnected or
            // the persisted radio-off state when no network is remembered.
            notify(Disconnected);
        }
    }

    void scan() override
    {
        std::lock_guard<std::recursive_mutex> lock(state_mutex_);
        if (scan_active_) return;
        scan_count_ = 0;
        if (!started_ || !enabled_) {
            notify(ScanDone);
            return;
        }

        // A connect attempt owns the driver's scan engine until it finishes.
        // Give an explicit network scan priority over automatic reconnection.
        // Hold the same lock as retry_cb so an already dispatched timer cannot
        // sneak another connect in between disconnect and scan_start.
        scan_active_ = true;
        const bool associated = connected();
        resume_after_scan_ = !associated && last_ssid_[0] != '\0';
        pending_connect_ = false;
        retry_scheduled_ = false;
        if (retry_timer_ != nullptr) (void)esp_timer_stop(retry_timer_);
        if (!associated) {
            connect_in_progress_ = false;
            const esp_err_t err = esp_wifi_disconnect();
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "Stopping WiFi connection for scan failed: %s", esp_err_to_name(err));
            }
        }
        const esp_err_t err = esp_wifi_scan_start(nullptr, false);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "WiFi scan failed to start: %s", esp_err_to_name(err));
            finish_scan();
        }
    }

    size_t scan_results(Network *out, size_t capacity) const override
    {
        std::lock_guard<std::recursive_mutex> lock(state_mutex_);
        const size_t count = scan_count_ < capacity ? scan_count_ : capacity;
        if (out != nullptr && count != 0) memcpy(out, scan_results_, count * sizeof(Network));
        return scan_count_;
    }

    void connect(const char *ssid, const char *pass) override
    {
        std::lock_guard<std::recursive_mutex> lock(state_mutex_);
        if (!started_ || !enabled_ || ssid == nullptr || pass == nullptr) {
            return;
        }

        wifi_config_t config = {};
        strlcpy(reinterpret_cast<char *>(config.sta.ssid), ssid, sizeof(config.sta.ssid));
        strlcpy(reinterpret_cast<char *>(config.sta.password), pass, sizeof(config.sta.password));
        config.sta.bssid_set = false;
        config.sta.channel = 0;
        // threshold.authmode is the *minimum* acceptable AP security. The enum is
        // ordered OPEN < WEP < WPA_PSK < WPA2_PSK < WPA_WPA2_PSK < ... < WPA3_PSK,
        // so anything above WPA_PSK silently filters out ordinary WPA2 routers and
        // the driver loops on "Haven't to connect to a suitable AP now!".
        config.sta.threshold.authmode = pass[0] == '\0' ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;
        config.sta.pmf_cfg.capable = true;
        config.sta.pmf_cfg.required = false;
        const bool replacing_connection = associated_.load() || connect_in_progress_;
        has_connected_ = false;
        has_ip_ = false;
        pending_connect_ = false;
        retry_scheduled_ = false;
        connect_in_progress_ = false;
        intentional_disconnect_pending_ = replacing_connection;
        associated_.store(false);
        retries_ = 0;
        backoff_index_ = 0;
        if (retry_timer_ != nullptr) (void)esp_timer_stop(retry_timer_);
        // Cancel any in-flight scan; esp_wifi_connect() fails while one is running.
        cancel_scan();
        const esp_err_t disconnect_err = esp_wifi_disconnect();
        if (disconnect_err != ESP_OK) intentional_disconnect_pending_ = false;
        const esp_err_t config_err = esp_wifi_set_config(WIFI_IF_STA, &config);
        if (config_err == ESP_OK) {
            strlcpy(last_ssid_, ssid, sizeof(last_ssid_));
            notify(Connecting);
            connect_in_progress_ = true;
            const esp_err_t err = esp_wifi_connect();
            if (err != ESP_OK) {
                connect_in_progress_ = false;
                ESP_LOGE(TAG, "esp_wifi_connect failed: %s", esp_err_to_name(err));
                connection_failed();
            }
        } else {
            ESP_LOGE(TAG, "WiFi configuration failed: %s", esp_err_to_name(config_err));
            notify(ConnectFailed);
        }
    }

    void forget() override
    {
        std::lock_guard<std::recursive_mutex> lock(state_mutex_);
        if (!started_) return;
        pending_connect_ = false;
        retry_scheduled_ = false;
        connect_in_progress_ = false;
        intentional_disconnect_pending_ = false;
        retries_ = 0;
        backoff_index_ = 0;
        if (retry_timer_ != nullptr) (void)esp_timer_stop(retry_timer_);
        last_ssid_[0] = '\0';
        associated_.store(false);
        (void)esp_wifi_disconnect();
        wifi_config_t empty = {};
        const esp_err_t config_err = esp_wifi_set_config(WIFI_IF_STA, &empty);
        wifi_config_t verify = {};
        const esp_err_t verify_err = esp_wifi_get_config(WIFI_IF_STA, &verify);
        ESP_LOGI(TAG, "forgot WiFi credentials: set=%s, verify=%s, ssid_length=%u",
                 esp_err_to_name(config_err), esp_err_to_name(verify_err),
                 verify_err == ESP_OK ? static_cast<unsigned>(strlen(
                     reinterpret_cast<const char *>(verify.sta.ssid))) : 0U);
        has_connected_ = false;
        has_ip_ = false;
        notify(Disconnected);
    }

    bool connected() const override
    {
        // A status getter runs on the LVGL task as well as service tasks.
        // On P4, querying the driver here is a synchronous C6 round trip.
        // Association events preserve the pre-DHCP meaning without that wait.
        return associated_.load();
    }

    bool has_ip() const override { return has_ip_; }

    bool enabled() const override { return enabled_; }
    void set_enabled(bool enabled) override
    {
        std::lock_guard<std::recursive_mutex> lock(state_mutex_);
        if (enabled == enabled_) return;
        enabled_ = enabled;
        retry_scheduled_ = false;
        connect_in_progress_ = false;
        intentional_disconnect_pending_ = false;
        if (!enabled) {
            associated_.store(false);
            has_ip_ = false;
        }
        write_enabled(enabled_);
        // The service task starts after the UI. Preserve an early toggle now;
        // start() will read the same persisted value before touching the radio.
        if (!started_) return;
        retries_ = 0;
        backoff_index_ = 0;
        if (retry_timer_ != nullptr) (void)esp_timer_stop(retry_timer_);
        if (enabled_) {
            // Connect from WIFI_EVENT_STA_START, not here: right after
            // esp_wifi_start() the station is not yet up and connect() returns
            // ESP_ERR_WIFI_STATE.
            pending_connect_ = last_ssid_[0] != 0;
            const esp_err_t err = esp_wifi_start();
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "WiFi enable failed: %s", esp_err_to_name(err));
                pending_connect_ = false;
                notify(Disconnected);
                return;
            }
            notify(pending_connect_ ? Connecting : Disconnected);
        } else {
            pending_connect_ = false;
            // Cancel any in-flight scan and drop its results: they are void once
            // the radio cycles, and a late SCAN_DONE would repopulate the UI with
            // networks from before the toggle.
            cancel_scan();
            scan_count_ = 0;
            (void)esp_wifi_disconnect();
            const esp_err_t err = esp_wifi_stop();
            if (err != ESP_OK) ESP_LOGE(TAG, "WiFi stop failed: %s", esp_err_to_name(err));
            notify(Disconnected);
        }
    }
    const char *last_ssid() const override { return last_ssid_; }

    bool ip_config(IpConfig *out) const override
    {
        if (out == nullptr || netif_ == nullptr || !has_ip_) return false;
        esp_netif_ip_info_t info = {};
        esp_netif_dns_info_t dns = {};
        if (esp_netif_get_ip_info(netif_, &info) != ESP_OK) return false;
        out->dhcp = dhcp_enabled_;
        out->ip = info.ip.addr;
        out->mask = info.netmask.addr;
        out->gateway = info.gw.addr;
        out->dns1 = esp_netif_get_dns_info(netif_, ESP_NETIF_DNS_MAIN, &dns) == ESP_OK
                        ? dns.ip.u_addr.ip4.addr : 0;
        out->dns2 = esp_netif_get_dns_info(netif_, ESP_NETIF_DNS_BACKUP, &dns) == ESP_OK
                        ? dns.ip.u_addr.ip4.addr : 0;
        return true;
    }

    bool set_ip_config(const IpConfig &config) override
    {
        std::lock_guard<std::recursive_mutex> lock(state_mutex_);
        if (netif_ == nullptr) return false;
        if (config.dhcp) {
            const esp_err_t err = esp_netif_dhcpc_start(netif_);
            if (err != ESP_OK && err != ESP_ERR_ESP_NETIF_DHCP_ALREADY_STARTED) return false;
        } else {
            // The client must stop before applying the address or its next lease
            // will overwrite the static configuration.
            (void)esp_netif_dhcpc_stop(netif_);
            esp_netif_ip_info_t info = {};
            info.ip.addr = config.ip;
            info.netmask.addr = config.mask;
            info.gw.addr = config.gateway;
            if (esp_netif_set_ip_info(netif_, &info) != ESP_OK) return false;
            esp_netif_dns_info_t dns = {};
            dns.ip.type = ESP_IPADDR_TYPE_V4;
            dns.ip.u_addr.ip4.addr = config.dns1;
            if (esp_netif_set_dns_info(netif_, ESP_NETIF_DNS_MAIN, &dns) != ESP_OK) return false;
            dns.ip.u_addr.ip4.addr = config.dns2;
            (void)esp_netif_set_dns_info(netif_, ESP_NETIF_DNS_BACKUP, &dns);
        }
        dhcp_enabled_ = config.dhcp;
        if (!persist_ip_config(config)) {
            ESP_LOGE(TAG, "WiFi IP configuration applied but NVS persistence failed");
            return false;
        }
        if (started_ && enabled_ && last_ssid_[0] != '\0') {
            cancel_scan();
            if (retry_timer_ != nullptr) (void)esp_timer_stop(retry_timer_);
            (void)esp_wifi_disconnect();
            pending_connect_ = false;
            schedule_retry();
        }
        return true;
    }

    bool mac(uint8_t out[6]) const override
    {
        return out != nullptr && esp_wifi_get_mac(WIFI_IF_STA, out) == ESP_OK;
    }

    bool rssi(int8_t *out) const override
    {
        if (out == nullptr) return false;
        wifi_ap_record_t record = {};
        if (esp_wifi_sta_get_ap_info(&record) != ESP_OK) return false;
        *out = record.rssi;
        return true;
    }

    void set_power_save(bool enabled) override
    {
        if (started_) (void)esp_wifi_set_ps(enabled ? WIFI_PS_MAX_MODEM : WIFI_PS_NONE);
    }

    bool set_hostname(const char *name) override
    {
        return netif_ != nullptr && name != nullptr && name[0] != '\0' &&
               esp_netif_set_hostname(netif_, name) == ESP_OK;
    }

private:
    static bool read_blob(const char *key, void *value, size_t size)
    {
        size_t length = size;
        return s_storage.get(key, value, &length) && length == size;
    }

    static bool persist_ip_config(const IpConfig &config)
    {
        const uint8_t dhcp = config.dhcp ? 1 : 0;
        if (!s_storage.set(kDhcpKey, &dhcp, sizeof(dhcp))) return false;
        if (config.dhcp) return true;

        return s_storage.set("net.ip", &config.ip, sizeof(config.ip)) &&
               s_storage.set("net.mask", &config.mask, sizeof(config.mask)) &&
               s_storage.set("net.gw", &config.gateway, sizeof(config.gateway)) &&
               s_storage.set("net.dns1", &config.dns1, sizeof(config.dns1)) &&
               s_storage.set("net.dns2", &config.dns2, sizeof(config.dns2));
    }

    void apply_stored_ip_config()
    {
        IpConfig config = {true, 0, 0, 0, 0, 0};
        uint8_t dhcp = 1;
        (void)read_blob(kDhcpKey, &dhcp, sizeof(dhcp));
        config.dhcp = dhcp != 0;
        if (!config.dhcp && read_blob("net.ip", &config.ip, sizeof(config.ip)) &&
                read_blob("net.mask", &config.mask, sizeof(config.mask)) &&
                read_blob("net.gw", &config.gateway, sizeof(config.gateway)) &&
                read_blob("net.dns1", &config.dns1, sizeof(config.dns1))) {
            (void)read_blob("net.dns2", &config.dns2, sizeof(config.dns2));
            (void)set_ip_config(config);
        } else {
            dhcp_enabled_ = true;
        }
    }

    static bool read_enabled()
    {
        nvs_handle_t handle;
        if (nvs_open(kStorageNamespace, NVS_READONLY, &handle) != ESP_OK) return true;
        uint8_t value = 1;
        const esp_err_t err = nvs_get_u8(handle, kWifiEnabledKey, &value);
        nvs_close(handle);
        return err == ESP_OK ? value != 0 : true;
    }

    static void write_enabled(bool enabled)
    {
        nvs_handle_t handle;
        if (nvs_open(kStorageNamespace, NVS_READWRITE, &handle) != ESP_OK) {
            ESP_LOGE(TAG, "NVS set key=%s open failed", kWifiEnabledKey);
            return;
        }
        const uint8_t value = enabled ? 1 : 0;
        esp_err_t err = nvs_set_u8(handle, kWifiEnabledKey, value);
        if (err == ESP_OK) err = nvs_commit(handle);
        uint8_t verified = 0;
        const bool readback_ok = err == ESP_OK &&
            nvs_get_u8(handle, kWifiEnabledKey, &verified) == ESP_OK && verified == value;
        nvs_close(handle);
        if (err != ESP_OK) ESP_LOGE(TAG, "NVS set key=%s failed: %s", kWifiEnabledKey, esp_err_to_name(err));
        else if (!readback_ok) ESP_LOGE(TAG, "NVS set key=%s readback failed", kWifiEnabledKey);
    }

    static void event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
    {
        auto *self = static_cast<DeviceWifi *>(arg);
        if (self == nullptr) return;
        std::lock_guard<std::recursive_mutex> lock(self->state_mutex_);
        if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
            // Events already queued before disable/forget must not restore a
            // route after the user deliberately took the station offline.
            if (!self->enabled_ || self->last_ssid_[0] == '\0') return;
            self->associated_.store(true);
            self->has_ip_ = true;
            ESP_LOGI(TAG, "WiFi IP acquired; clearing reconnect backoff");
            self->notify(GotIp);
        } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
            self->has_ip_ = false;
            self->notify(Disconnected);
        } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
            if (self->pending_connect_ && !self->scan_active_ && self->enabled_) {
                self->pending_connect_ = false;
                self->schedule_retry();
            }
        } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
            if (!self->enabled_ || self->last_ssid_[0] == '\0') return;
            const auto *connected = static_cast<const wifi_event_sta_connected_t *>(data);
            if (connected && self->different_ssid(connected->ssid, connected->ssid_len)) return;
            self->connect_in_progress_ = false;
            self->intentional_disconnect_pending_ = false;
            self->retry_scheduled_ = false;
            if (self->retry_timer_ != nullptr) (void)esp_timer_stop(self->retry_timer_);
            self->associated_.store(true);
            ESP_LOGI(TAG, "WiFi association established; waiting for IP");
        } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
            const auto *disconnected = static_cast<const wifi_event_sta_disconnected_t *>(data);
            const uint8_t reason = disconnected != nullptr ? disconnected->reason : 0;
            // disconnect()/set_config()/connect() return before the previous
            // AP's event reaches this task. It must not fail the new attempt.
            if (disconnected && self->different_ssid(disconnected->ssid, disconnected->ssid_len)) {
                self->intentional_disconnect_pending_ = false;
                ESP_LOGI(TAG, "WiFi ignored disconnect from previous SSID: reason=%u", reason);
                return;
            }
            if (self->intentional_disconnect_pending_ && reason == WIFI_REASON_ASSOC_LEAVE) {
                self->intentional_disconnect_pending_ = false;
                ESP_LOGI(TAG, "WiFi consumed requested disconnect; preserving new attempt");
                return;
            }
            self->intentional_disconnect_pending_ = false;
            self->connect_in_progress_ = false;
            self->associated_.store(false);
            // The lease dies with the association, and LOST_IP is not always
            // delivered on a drop, so clear it here as well.
            self->has_ip_ = false;
            if (disconnected != nullptr) {
                ESP_LOGW(TAG, "WiFi disconnected, reason=%u rssi=%d enabled=%d",
                         reason, disconnected->rssi, self->enabled_.load());
            }
            if (self->scan_active_) {
                // Includes the intentional disconnect that made room for the
                // scan, and a link loss during a connected background scan.
                self->resume_after_scan_ = self->enabled_ && self->last_ssid_[0] != '\0';
                self->notify(Disconnected);
                return;
            }
            // AUTH_EXPIRE / handshake timeouts are routinely transient, especially
            // on the first attempt after boot while the panel and PSRAM are still
            // settling. Retry ten times before moving to the long reconnect
            // backoff. A missing AP is also retried: it may simply be out of
            // range temporarily and should not disable automatic recovery.
            if (self->enabled_ && self->last_ssid_[0] != 0) {
                self->connection_failed();
                return;
            }
            self->retries_ = 0;
            self->notify(self->has_connected_ ? Disconnected : ConnectFailed);
        } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
            if (self->cancelled_scan_events_ != 0) {
                --self->cancelled_scan_events_;
                if (!self->scan_active_) (void)esp_wifi_clear_ap_list();
                return;
            }
            // scan_stop also produces SCAN_DONE. Do not publish cancelled or
            // radio-off results or let them restart a previous connection.
            if (!self->scan_active_ || !self->enabled_) {
                (void)esp_wifi_clear_ap_list();
                return;
            }
            self->scan_count_ = 0;
            const auto *done = static_cast<const wifi_event_sta_scan_done_t *>(data);
            if (done != nullptr && done->status != 0) {
                ESP_LOGW(TAG, "WiFi scan failed, status=%u", static_cast<unsigned>(done->status));
                (void)esp_wifi_clear_ap_list();
                self->finish_scan();
                return;
            }
            uint16_t count = 0;
            if (esp_wifi_scan_get_ap_num(&count) != ESP_OK || count == 0) {
                (void)esp_wifi_clear_ap_list();
                self->finish_scan();
                return;
            }
            uint16_t fetch = count < kWifiMaxNetworks ? count : kWifiMaxNetworks;
            if (esp_wifi_scan_get_ap_records(&fetch, s_wifi_records) == ESP_OK) {
                self->scan_count_ = 0;
                for (uint16_t i = 0; i < fetch && self->scan_count_ < 20; ++i) {
                    const char *ssid = reinterpret_cast<const char *>(s_wifi_records[i].ssid);
                    bool duplicate = false;
                    for (size_t existing = 0; existing < self->scan_count_; ++existing) {
                        if (strcmp(self->scan_results_[existing].ssid, ssid) == 0) { duplicate = true; break; }
                    }
                    if (duplicate || ssid[0] == '\0') continue;
                    Network &network = self->scan_results_[self->scan_count_++];
                    strlcpy(network.ssid, ssid, sizeof(network.ssid));
                    network.rssi = s_wifi_records[i].rssi;
                    network.secured = s_wifi_records[i].authmode != WIFI_AUTH_OPEN;
                }
                for (size_t i = 1; i < self->scan_count_; ++i) {
                    Network current = self->scan_results_[i];
                    size_t j = i;
                    while (j > 0 && self->scan_results_[j - 1].rssi < current.rssi) {
                        self->scan_results_[j] = self->scan_results_[j - 1]; --j;
                    }
                    self->scan_results_[j] = current;
                }
                if (self->connected()) {
                    const char *connected_ssid = self->last_ssid_;
                    for (size_t i = 0; i < self->scan_count_; ++i) {
                        if (strcmp(self->scan_results_[i].ssid, connected_ssid) == 0 && i != 0) {
                            Network connected = self->scan_results_[i];
                            memmove(&self->scan_results_[1], &self->scan_results_[0], i * sizeof(Network));
                            self->scan_results_[0] = connected;
                            break;
                        }
                    }
                }
            } else {
                (void)esp_wifi_clear_ap_list();
            }
            self->finish_scan();
        }
        (void)data;
    }

    bool different_ssid(const uint8_t *ssid, size_t length) const
    {
        // Missing SSID metadata cannot establish that an event is stale.
        return length != 0 && (length != strlen(last_ssid_) ||
               length > 32 || memcmp(ssid, last_ssid_, length) != 0);
    }

    void finish_scan()
    {
        scan_active_ = false;
        const bool resume = resume_after_scan_;
        resume_after_scan_ = false;
        if (resume && started_ && enabled_ && last_ssid_[0] != '\0' && !connected()) {
            schedule_retry();
        }
        // Even start/read failures must finish the UI's "Scanning..." state.
        notify(ScanDone);
    }

    void cancel_scan()
    {
        const bool was_active = scan_active_;
        scan_active_ = false;
        resume_after_scan_ = false;
        // The accepted scan has one completion event, even if already queued
        // before scan_stop. Consume it before accepting a newer scan's results.
        if (was_active) ++cancelled_scan_events_;
        (void)esp_wifi_scan_stop();
        if (was_active) {
            scan_count_ = 0;
            notify(ScanDone);
        }
    }

    // A synchronous driver/RPC failure may not emit DISCONNECTED. It must
    // advance the same recovery policy as a failed over-the-air attempt.
    void connection_failed()
    {
        ++retries_;
        if (retries_ <= kMaxRetries) {
            ESP_LOGW(TAG, "Retrying connect (%u/%u)", retries_, kMaxRetries);
            schedule_retry();
        } else {
            retries_ = 0;
            schedule_backoff();
        }
        notify(Connecting);
    }

    bool ensure_retry_timer()
    {
        // P4 driver calls wait for a C6 RPC response. Never do that (or wait
        // for state_mutex_) on the shared esp_timer task. Keep one worker for
        // the lifetime of this HAL adapter, and coalesce timer notifications.
        if (retry_task_ == nullptr &&
                xTaskCreate(&DeviceWifi::retry_worker, "wifi_reconnect", 4096,
                            this, 4, &retry_task_) != pdPASS) {
            ESP_LOGE(TAG, "Cannot create WiFi reconnect worker");
            notify(ConnectFailed);
            return false;
        }
        if (retry_timer_ == nullptr) {
            const esp_timer_create_args_t args = {
                .callback = &DeviceWifi::retry_cb,
                .arg = this,
                .dispatch_method = ESP_TIMER_TASK,
                .name = "wifi_retry",
                .skip_unhandled_events = true,
            };
            const esp_err_t err = esp_timer_create(&args, &retry_timer_);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Cannot create WiFi retry timer: %s", esp_err_to_name(err));
                notify(ConnectFailed);
                return false;
            }
        }
        return true;
    }

    void schedule_retry()
    {
        if (!ensure_retry_timer()) return;
        retry_scheduled_ = true;
        (void)esp_timer_stop(retry_timer_);
        // Keep the first ten attempts responsive; the long backoff starts only
        // after all ten have failed.
        const uint8_t delay_seconds = retries_ == 0 ? 1 : retries_;
        (void)esp_timer_start_once(retry_timer_, static_cast<uint64_t>(delay_seconds) * 1000000ULL);
    }

    void schedule_backoff()
    {
        if (!ensure_retry_timer()) return;
        retry_scheduled_ = true;
        static constexpr uint32_t kBackoffMinutes[] = {1, 3, 5, 10, 30};
        const uint32_t minutes = kBackoffMinutes[backoff_index_];
        backoff_index_ = (backoff_index_ + 1) % (sizeof(kBackoffMinutes) / sizeof(kBackoffMinutes[0]));
        ESP_LOGW(TAG, "WiFi retries exhausted; reconnecting in %u minute%s",
                 minutes, minutes == 1 ? "" : "s");
        (void)esp_timer_stop(retry_timer_);
        (void)esp_timer_start_once(retry_timer_, static_cast<uint64_t>(minutes) * 60ULL * 1000000ULL);
    }

    static void retry_cb(void *arg)
    {
        auto *self = static_cast<DeviceWifi *>(arg);
        if (self != nullptr && self->retry_task_ != nullptr) xTaskNotifyGive(self->retry_task_);
    }

    static void retry_worker(void *arg)
    {
        auto *self = static_cast<DeviceWifi *>(arg);
        for (;;) {
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            std::lock_guard<std::recursive_mutex> lock(self->state_mutex_);
            if (!self->retry_scheduled_) continue;
            self->retry_scheduled_ = false;
            if (!self->enabled_ || !self->started_ || self->scan_active_ ||
                    self->last_ssid_[0] == '\0' || self->connected() || self->connect_in_progress_) continue;
            ESP_LOGI(TAG, "WiFi reconnect attempt: retry=%u internal=%u largest_internal=%u dma=%u largest_dma=%u",
                     self->retries_,
                     static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                     static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                     static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)),
                     static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)));
            self->connect_in_progress_ = true;
            const esp_err_t err = esp_wifi_connect();
            if (err != ESP_OK) {
                self->connect_in_progress_ = false;
                ESP_LOGE(TAG, "Retry esp_wifi_connect failed: %s", esp_err_to_name(err));
                self->connection_failed();
            }
        }
    }

    void notify(Event event)
    {
        if (event == GotIp) {
            connect_in_progress_ = false;
            intentional_disconnect_pending_ = false;
            retry_scheduled_ = false;
            has_connected_ = true; retries_ = 0; backoff_index_ = 0;
            if (retry_timer_ != nullptr) (void)esp_timer_stop(retry_timer_);
        }
        if (callback_ != nullptr) callback_(event, callback_context_);
    }
    static constexpr uint8_t kMaxRetries = 10;
    // UI, ESP event-loop and reconnect-worker tasks issue driver operations.
    // Recursive because startup applies stored IP settings through this class.
    mutable std::recursive_mutex state_mutex_;
    bool scan_active_ = false;
    bool connect_in_progress_ = false;
    bool retry_scheduled_ = false;
    bool intentional_disconnect_pending_ = false;
    bool resume_after_scan_ = false;
    size_t cancelled_scan_events_ = 0;
    esp_netif_t *netif_ = nullptr;
    bool started_ = false;
    std::atomic<bool> associated_{false};
    std::atomic<bool> enabled_{true};
    EventCallback callback_ = nullptr;
    void *callback_context_ = nullptr;
    Network scan_results_[20] = {};
    size_t scan_count_ = 0;
    bool has_connected_ = false;
    // Read by route/service tasks without taking the driver-operation lock.
    std::atomic<bool> has_ip_{false};
    bool dhcp_enabled_ = true;
    volatile bool pending_connect_ = false;
    uint8_t retries_ = 0;
    uint8_t backoff_index_ = 0;
    esp_timer_handle_t retry_timer_ = nullptr;
    TaskHandle_t retry_task_ = nullptr;
    char last_ssid_[33] = {};
};

class Axp2101Power final : public IPower {
public:
    bool readBattery(int *percent, bool *charging) override
    {
        if (percent == nullptr || charging == nullptr || !ensureDevice()) {
            return false;
        }
        uint8_t status1 = 0;
        uint8_t status2 = 0;
        uint8_t capacity = 0;
        if (!readRegister(0x00, &status1) || !readRegister(0x01, &status2) ||
                !readRegister(0xA4, &capacity) || (status1 & (1U << 3)) == 0 || capacity > 100) {
            return false;
        }
        *percent = capacity;
        *charging = (status2 >> 5) == 0x01;
        return true;
    }

private:
    bool ensureDevice()
    {
        if (device_ != nullptr) {
            return true;
        }
        i2c_device_config_t config = {};
        config.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        config.device_address = kAxp2101Address;
        config.scl_speed_hz = 100000;
        return i2c_master_bus_add_device(bsp_i2c_get_handle(), &config, &device_) == ESP_OK;
    }

    bool readRegister(uint8_t reg, uint8_t *value)
    {
        return i2c_master_transmit_receive(device_, &reg, 1, value, 1, 50) == ESP_OK;
    }

    i2c_master_dev_handle_t device_ = nullptr;
};

class DeviceSystemInfo final : public ISystemInfo {
public:
    uint32_t free_heap() const override { return esp_get_free_heap_size(); }
    uint32_t free_psram() const override { return heap_caps_get_free_size(MALLOC_CAP_SPIRAM); }
    uint32_t uptime_seconds() const override
    {
        return static_cast<uint32_t>(esp_timer_get_time() / 1000000ULL);
    }
    const char *reset_reason() const override
    {
        switch (esp_reset_reason()) {
        case ESP_RST_POWERON: return "Power on";
        case ESP_RST_SW: return "Software restart";
        case ESP_RST_PANIC: return "Software crash";
        case ESP_RST_INT_WDT:
        case ESP_RST_TASK_WDT:
        case ESP_RST_WDT: return "Watchdog";
        case ESP_RST_BROWNOUT: return "Brownout";
        case ESP_RST_DEEPSLEEP: return "Deep sleep wake";
        default: return "Other";
        }
    }
    const char *idf_version() const override { return esp_get_idf_version(); }
    const char *app_version() const override { return esp_app_get_description()->version; }
    bool chip_id(uint8_t out[6]) const override
    {
        return out != nullptr && esp_efuse_mac_get_default(out) == ESP_OK;
    }
    bool storage_bytes(uint32_t *used, uint32_t *total) const override
    {
        size_t used_bytes = 0;
        size_t total_bytes = 0;
        if (used == nullptr || total == nullptr ||
                esp_spiffs_info("storage", &total_bytes, &used_bytes) != ESP_OK) return false;
        *used = static_cast<uint32_t>(used_bytes);
        *total = static_cast<uint32_t>(total_bytes);
        return true;
    }
};

DeviceBrightness s_brightness;
#if CONFIG_IDF_TARGET_ESP32P4
SystemRtc s_rtc;
#else
Pcf85063Rtc s_rtc;
#endif
esp_codec_dev_handle_t s_speaker = nullptr;
int s_volume = 85;

bool ensure_speaker()
{
    if (s_speaker != nullptr) return true;

    const size_t internal_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const size_t largest_internal = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (internal_free < kAudioInitMinInternalFree ||
            largest_internal < kAudioInitMinInternalBlock) {
        ESP_LOGW(TAG, "speaker initialization deferred: internal=%u largest=%u",
                 (unsigned)internal_free, (unsigned)largest_internal);
        return false;
    }

    s_speaker = bsp_audio_codec_speaker_init();
    if (s_speaker == nullptr) return false;
    esp_codec_dev_sample_info_t format = {};
    format.bits_per_sample = 16;
    format.channel = 1;
    format.sample_rate = kAlarmSampleRate;
    const int open_err = esp_codec_dev_open(s_speaker, &format);
    if (open_err != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "speaker codec open failed: 0x%x", open_err);
        s_speaker = nullptr;
        return false;
    }
    const int volume_err = esp_codec_dev_set_out_vol(s_speaker, s_volume);
    if (volume_err != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "speaker volume setup failed: 0x%x", volume_err);
        (void)esp_codec_dev_close(s_speaker);
        s_speaker = nullptr;
        return false;
    }
    const int mute_err = esp_codec_dev_set_out_mute(s_speaker, false);
    if (mute_err != ESP_CODEC_DEV_OK) {
        ESP_LOGE(TAG, "speaker unmute failed: 0x%x", mute_err);
        (void)esp_codec_dev_close(s_speaker);
        s_speaker = nullptr;
        return false;
    }
    return true;
}

bool write_alarm_tone(uint32_t frequency_hz, uint32_t duration_ms)
{
    int16_t samples[256] = {};
    const size_t total = kAlarmSampleRate * duration_ms / 1000;
    size_t written = 0;
    while (written < total) {
        const size_t count = (total - written) < 256 ? total - written : 256;
        for (size_t i = 0; i < count; ++i) {
            const size_t sample_index = written + i;
            const float phase = 2.0f * kPi * static_cast<float>(frequency_hz) *
                                static_cast<float>(sample_index) / static_cast<float>(kAlarmSampleRate);
            const size_t edge = sample_index < (total - sample_index) ? sample_index : total - sample_index;
            const float envelope = edge < 180 ? static_cast<float>(edge) / 180.0f : 1.0f;
            samples[i] = frequency_hz == 0 ? 0 : static_cast<int16_t>(14000.0f * envelope * sinf(phase));
        }
        if (esp_codec_dev_write(s_speaker, samples, static_cast<int>(count * sizeof(samples[0]))) != ESP_CODEC_DEV_OK) {
            return false;
        }
        written += count;
    }
    return true;
}
// Touch owns the shared GPIO ISR service, so sample the switch in a task.
void reset_button_task(void *)
{
#if CONFIG_IDF_TARGET_ESP32P4
#if !CONFIG_CRYSTAL_MODE_KIOSK
    CrystalRestartHold hold;
#endif
    int32_t previous = CrystalRestartHold::kInactive;
    for (;;) {
#if !CONFIG_CRYSTAL_MODE_KIOSK
        const bool level = gpio_get_level(kResetButtonGpio) != 0;
#endif
        const uint32_t now = crystal_hal_button_now_ms();
#if CONFIG_CRYSTAL_MODE_KIOSK
        const int32_t remaining = CrystalRestartHold::kInactive;
#else
        const int32_t remaining = hold.sample(!level, now);
#endif
        s_restart_hold_remaining.store(remaining);
        for (gpio_num_t gpio : kP3ButtonGpios) {
            s_button_stream.sample(static_cast<CrystalButtonId>(gpio), gpio_get_level(gpio) != 0,
                now, s_button_epoch.load(), gpio == kResetButtonGpio && remaining == 0);
        }
        if (previous < 0 && remaining >= 0) {
            ESP_LOGI(TAG, "GPIO2 restart hold started; release to cancel");
            if (s_button_callback != nullptr) s_button_callback();
        } else if (previous >= 0 && remaining < 0) {
            ESP_LOGI(TAG, "GPIO2 restart hold cancelled");
        } else if (previous > 0 && remaining == 0) {
            ESP_LOGI(TAG, "GPIO2 held 5 seconds; software restart requested");
        }
        previous = remaining;
        vTaskDelay(pdMS_TO_TICKS(kResetPollMs));
    }
#else
    uint32_t held_ms = 0;
#if !CONFIG_CRYSTAL_MODE_KIOSK
    bool armed = false;
#endif
    bool pressed = false;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(kResetPollMs));

        if (gpio_get_level(kResetButtonGpio) != 0) {
            if (held_ms >= kResetPollMs) ESP_LOGI(TAG, "reset button released after %ums", (unsigned)held_ms);
            held_ms = 0;
#if !CONFIG_CRYSTAL_MODE_KIOSK
            armed = false;
#endif
            pressed = false;
            continue;
        }

        if (!pressed) {
            pressed = true;
            if (s_button_callback != nullptr) s_button_callback();
        }
        held_ms += kResetPollMs;

        // Log once per press so a partial hold is visible in the console.
#if !CONFIG_CRYSTAL_MODE_KIOSK
        if (!armed && held_ms >= 1000) {
            armed = true;
            ESP_LOGW(TAG, "reset button held, rebooting in %ums unless released",
                     (unsigned)(kResetHoldMs - held_ms));
        }

        if (held_ms >= kResetHoldMs) {
            ESP_LOGW(TAG, "reset button held %ums, restarting", (unsigned)held_ms);
            // Flush the log line before the reset drops the UART.
            vTaskDelay(pdMS_TO_TICKS(50));
            esp_restart();
        }
#endif
    }
#endif
}

void start_reset_button()
{
    gpio_config_t config = {};
    config.pin_bit_mask = 0;
#if CONFIG_IDF_TARGET_ESP32P4
    for (gpio_num_t gpio : kP3ButtonGpios) config.pin_bit_mask |= 1ULL << gpio;
#else
    config.pin_bit_mask = 1ULL << kResetButtonGpio;
#endif
    config.mode = GPIO_MODE_INPUT;
    config.pull_up_en = GPIO_PULLUP_ENABLE;
    config.pull_down_en = GPIO_PULLDOWN_DISABLE;
    config.intr_type = GPIO_INTR_DISABLE;

    const esp_err_t err = gpio_config(&config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "reset button gpio_config failed: %s", esp_err_to_name(err));
        return;
    }

    if (xTaskCreate(reset_button_task, "reset_btn", 2560, nullptr, 3, nullptr) != pdPASS) {
        ESP_LOGE(TAG, "reset button task creation failed");
        return;
    }
#if CONFIG_IDF_TARGET_ESP32P4
    s_button_available.store(true);
#endif
#if CONFIG_CRYSTAL_MODE_KIOSK
    ESP_LOGI(TAG, "Physical buttons ready; system restart hold disabled in kiosk mode");
#else
    ESP_LOGI(TAG, "reset button ready on GPIO%d, hold %ums to reboot",
             (int)kResetButtonGpio, (unsigned)kResetHoldMs);
#endif
}

// DNS health monitoring state
struct DnsHealthMonitor {
    TaskHandle_t task = nullptr;
    uint8_t failure_count = 0;
    int64_t last_check_time = 0;
    bool enabled = true;

    static constexpr uint32_t kCheckIntervalMs = 60000;  // 60 seconds
    static constexpr uint8_t kFailureThreshold = 3;
    // Use Cloudflare's public DNS - globally available and rarely blocked
    static constexpr const char* kProbeHostname = "one.one.one.one";  // Cloudflare's 1.1.1.1 domain
    static constexpr uint32_t kProbeTimeoutMs = 5000;
};

static DnsHealthMonitor s_dns_monitor;

static bool dns_probe_check()
{
    struct addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo *result = nullptr;
    const int err = getaddrinfo(DnsHealthMonitor::kProbeHostname, "80", &hints, &result);

    if (result != nullptr) {
        freeaddrinfo(result);
    }

    if (err == 0) {
        return true;
    }

    // Error 202 = EAI_ADDRFAMILY is the smoking gun
    if (err == 202) {
        ESP_LOGW(TAG, "DNS health check: getaddrinfo returned 202 (EAI_ADDRFAMILY)");
    }

    return false;
}

extern DeviceWifi s_wifi;

static void dns_recovery_reboot()
{
    ESP_LOGE(TAG, "DNS resolver corruption detected (ESP-IDF bug: esp-tls socket leak)");
    ESP_LOGE(TAG, "WiFi cycle cannot fix this - socket leak persists in lwip layer");
    ESP_LOGE(TAG, "System restart required for recovery");

    // Give time for log to flush
    vTaskDelay(pdMS_TO_TICKS(1000));

    esp_restart();
}

static void dns_health_monitor_task(void *arg)
{
    (void)arg;

    ESP_LOGI(TAG, "DNS health monitor started (check every %u seconds)",
             DnsHealthMonitor::kCheckIntervalMs / 1000);

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(DnsHealthMonitor::kCheckIntervalMs));

        if (!s_dns_monitor.enabled) {
            continue;
        }

        // Only check when we have network connectivity
        if (!crystal_network_has_ip()) {
            s_dns_monitor.failure_count = 0;
            continue;
        }

        s_dns_monitor.last_check_time = esp_timer_get_time();

        if (dns_probe_check()) {
            // DNS working normally
            if (s_dns_monitor.failure_count > 0) {
                ESP_LOGI(TAG, "DNS health check: recovered (was %u failures)",
                         s_dns_monitor.failure_count);
            }
            s_dns_monitor.failure_count = 0;
        } else {
            // DNS failure detected
            s_dns_monitor.failure_count++;
            ESP_LOGW(TAG, "DNS health check failed (%u/%u)",
                     s_dns_monitor.failure_count, DnsHealthMonitor::kFailureThreshold);

            if (s_dns_monitor.failure_count >= DnsHealthMonitor::kFailureThreshold) {
                // DNS is definitely broken, initiate recovery
                // WiFi cycle doesn't work - socket leak persists in lwip layer
                // Only reboot can clear it
                dns_recovery_reboot();
            }
        }
    }
}

static void start_dns_health_monitor()
{
    if (s_dns_monitor.task != nullptr) {
        return;
    }

    if (xTaskCreate(dns_health_monitor_task, "dns_health", 4096, nullptr, 2, &s_dns_monitor.task) != pdPASS) {
        ESP_LOGE(TAG, "DNS health monitor task creation failed");
        return;
    }

    ESP_LOGI(TAG, "DNS health monitor initialized (workaround for ESP-IDF socket leak bug)");
}

DeviceWifi s_wifi;
DeviceTouch s_touch;
Axp2101Power s_power;
DeviceSystemInfo s_system_info;
CrystalHal s_hal = {&s_brightness, &s_rtc, &s_wifi, &s_storage, &s_touch, &s_power, &s_system_info};

} // namespace

CrystalHal &hal()
{
    return s_hal;
}

extern "C" bool crystal_network_has_ip(void)
{
    return s_wifi.has_ip() || crystal_ethernet_is_connected();
}

bool crystal_hal_set_volume(int volume)
{
    if (volume < 0) volume = 0;
    if (volume > kVolumeMax) volume = kVolumeMax;
    if (!ensure_speaker()) return false;
    // Same operation as reference bsp_extra_codec_volume_set().
    if (esp_codec_dev_set_out_vol(s_speaker, volume) != ESP_CODEC_DEV_OK) {
        return false;
    }
    s_volume = volume;
    return true;
}

int crystal_hal_get_volume()
{
    // Reading the cached value must not initialize I2S while another service
    // is using scarce internal heap for TLS or other DMA-capable buffers.
    return s_volume;
}

void crystal_hal_init()
{
    // Restore user controls after NVS and the board display have initialized.
    uint8_t brightness = s_brightness.get();
    size_t brightness_len = sizeof(brightness);
    if (s_storage.get("brightness", &brightness, &brightness_len) &&
        brightness_len == sizeof(brightness)) {
        s_brightness.restore_cached(brightness);
    } else {
        s_brightness.restore_cached(s_brightness.get());
    }
#if CONFIG_IDF_TARGET_ESP32P4
    // The previous P4 UI used 0..95, where 95 was full duty and 0 could leave
    // the user with a black panel. Migrate that persisted scale once; values
    // selected after this firmware update are left untouched.
    uint8_t brightness_scale_version = 0;
    size_t brightness_scale_version_len = sizeof(brightness_scale_version);
    const bool has_brightness_scale_version =
        s_storage.get("bright.scale", &brightness_scale_version, &brightness_scale_version_len) &&
        brightness_scale_version_len == sizeof(brightness_scale_version);
    if (!has_brightness_scale_version || brightness_scale_version < kBrightnessScaleVersion) {
        const uint8_t migrated_brightness = brightness == 0 ? 1 : brightness == 95 ? 100 : brightness;
        if (migrated_brightness != brightness) {
            brightness = migrated_brightness;
            (void)s_storage.set("brightness", &brightness, sizeof(brightness));
            ESP_LOGI(TAG, "Migrated stored brightness to P4 1..100 scale: %u%%",
                     static_cast<unsigned>(brightness));
        }
        brightness_scale_version = kBrightnessScaleVersion;
        (void)s_storage.set("bright.scale", &brightness_scale_version,
                            sizeof(brightness_scale_version));
    }
    s_brightness.restore_cached(brightness);
#endif

    // Scale the boot-screen brightness too, retaining the user preference in NVS.
    uint8_t saving = 0;
    size_t saving_len = sizeof(saving);
    if (s_storage.get("power.saving", &saving, &saving_len) &&
            saving_len == sizeof(saving) && saving != 0) {
        s_brightness.restore_cached(crystal_effective_brightness(s_brightness.get(), true));
    }

    // The codec is initialized lazily by the volume adapter. Apply the saved
    // value here so audio uses the user's setting before the quick panel opens.
    uint8_t volume = 85;
    size_t volume_len = sizeof(volume);
    if (s_storage.get("volume", &volume, &volume_len) &&
        volume_len == sizeof(volume)) {
        s_volume = volume;
        (void)crystal_hal_set_volume(volume);
    }

    start_reset_button();

    // Start DNS health monitoring (ESP-IDF bug workaround)
    // Probes one.one.one.one (Cloudflare) - globally available
    start_dns_health_monitor();
}

void crystal_hal_bind_touch(void *lvgl_input_device)
{
    s_touch.bind(lvgl_input_device);
}

void crystal_hal_set_button_callback(crystal_hal_button_callback_t callback)
{
    s_button_callback = callback;
}

int32_t crystal_hal_restart_hold_remaining_ms()
{
#if CONFIG_IDF_TARGET_ESP32P4
    return s_restart_hold_remaining.load();
#else
    return CrystalRestartHold::kInactive;
#endif
}

bool crystal_hal_button_available(CrystalButtonId button)
{
#if CONFIG_IDF_TARGET_ESP32P4
    for (gpio_num_t gpio : kP3ButtonGpios)
        if (button == static_cast<CrystalButtonId>(gpio)) return s_button_available.load();
    return false;
#else
    (void)button; return false;
#endif
}
bool crystal_hal_button_state(CrystalButtonId button, CrystalButtonState *out)
{
    if (!out || !crystal_hal_button_available(button)) return false;
#if CONFIG_IDF_TARGET_ESP32P4
    *out = s_button_stream.state(button); return true;
#else
    return false;
#endif
}
bool crystal_hal_button_poll(CrystalButtonEvent *out)
{
#if CONFIG_IDF_TARGET_ESP32P4
    return s_button_stream.poll(out);
#else
    (void)out; return false;
#endif
}
void crystal_hal_button_set_epoch(uint32_t epoch)
{
#if CONFIG_IDF_TARGET_ESP32P4
    s_button_epoch.store(epoch);
#else
    (void)epoch;
#endif
}
uint32_t crystal_hal_button_now_ms() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void crystal_hal_timer_alarm()
{
    if (!ensure_speaker()) {
        ESP_LOGE(TAG, "speaker initialization failed");
        return;
    }

    esp_err_t amp_err = bsp_audio_poweramp_enable(true);
    if (amp_err != ESP_OK) {
        ESP_LOGE(TAG, "speaker amplifier enable failed: %s", esp_err_to_name(amp_err));
    }
    const bool played = write_alarm_tone(880, 120) && write_alarm_tone(0, 55) &&
                        write_alarm_tone(1175, 120) && write_alarm_tone(0, 55) &&
                        write_alarm_tone(880, 180) && write_alarm_tone(0, 40);
    amp_err = bsp_audio_poweramp_enable(false);
    if (amp_err != ESP_OK) {
        ESP_LOGE(TAG, "speaker amplifier disable failed: %s", esp_err_to_name(amp_err));
    }
    if (played) ESP_LOGI(TAG, "timer alarm played");
    else ESP_LOGE(TAG, "timer alarm playback failed");
}
