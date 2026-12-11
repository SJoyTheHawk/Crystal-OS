/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "crystal_admin.hpp"
#include "crystal_crypto.hpp"
#include "bootloader_random.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_system.h"
#include "nvs.h"
#include "sodium.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#if CONFIG_ESP_CONSOLE_UART
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "soc/uart_pins.h"
#endif
#if CONFIG_CRYSTAL_ADMIN_RESET_GPIO2
#include "driver/gpio.h"
#endif
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <mutex>
#include <string.h>

namespace {
constexpr const char *TAG = "crystal_admin";
class NvsBackend final : public crystal_admin::Backend {
public:
    void seed()
    {
        // Run before board, ADC and radio startup. Later salt/reset generation
        // uses this private stream, including on an offline S3.
        bootloader_random_enable();
        esp_fill_random(key_, sizeof(key_));
#if !CONFIG_IDF_TARGET_ESP32P4
        bootloader_random_disable();
#endif
    }
    crystal_admin::Load load(crystal_admin::Credential &out) override
    {
        nvs_handle_t handle;
        auto error = nvs_open("crystal_admin", NVS_READONLY, &handle);
        if (error == ESP_ERR_NVS_NOT_FOUND) return crystal_admin::Load::Missing;
        if (error != ESP_OK) return crystal_admin::Load::Error;
        size_t size = sizeof(out);
        error = nvs_get_blob(handle, "credential", &out, &size);
        nvs_close(handle);
        if (error == ESP_ERR_NVS_NOT_FOUND) return crystal_admin::Load::Missing;
        return error == ESP_OK && size == sizeof(out) ? crystal_admin::Load::Found : crystal_admin::Load::Error;
    }
    bool save(const crystal_admin::Credential &credential) override
    {
        nvs_handle_t handle;
        if (nvs_open("crystal_admin", NVS_READWRITE, &handle) != ESP_OK) return false;
        auto error = nvs_set_blob(handle, "credential", &credential, sizeof(credential));
        if (error == ESP_OK) error = nvs_commit(handle);
        nvs_close(handle);
        return error == ESP_OK;
    }
    void random(uint8_t *out, size_t size) override
    {
        while (size != 0) {
            uint8_t block[64];
            const uint8_t nonce[crypto_stream_chacha20_NONCEBYTES] = {};
            crypto_stream_chacha20(block, sizeof(block), nonce, key_);
            const size_t count = size < 32 ? size : 32;
            memcpy(out, block, count);
            memcpy(key_, block + 32, sizeof(key_)); // Rekey after each output.
            sodium_memzero(block, sizeof(block));
            out += count;
            size -= count;
        }
    }
    uint64_t now_ms() const override { return esp_timer_get_time() / 1000; }
private:
    uint8_t key_[crypto_stream_chacha20_KEYBYTES] = {};
};
NvsBackend s_backend;
crystal_admin::Auth s_auth(s_backend);
std::mutex s_mutex;
bool s_initialized = false;
TaskHandle_t s_console = nullptr;

void command(char *line)
{
    char *save = nullptr;
    const char *prefix = strtok_r(line, " \r\t", &save);
    if (!prefix || strcmp(prefix, "admin")) return;
    const char *operation = strtok_r(nullptr, " \r\t", &save);
    const char *first = strtok_r(nullptr, " \r\t", &save);
    const char *pin = strtok_r(nullptr, " \r\t", &save);
    const char *confirm = strtok_r(nullptr, " \r\t", &save);
    const bool extra = strtok_r(nullptr, " \r\t", &save) != nullptr;
    std::lock_guard<std::mutex> lock(s_mutex);
    auto result = crystal_admin::Result::InvalidPin;
    if (operation && !strcmp(operation, "status") && !first) {
        ESP_LOGI(TAG, "Administrator PIN provisioned=%d", s_auth.provisioned());
        return;
    }
    if (operation && !strcmp(operation, "reset") && !first) {
        char token[crystal_admin::kTokenSize] = {};
        result = s_auth.issue_reset_token(token);
        if (result == crystal_admin::Result::Ok) ESP_LOGW(TAG, "Single-use reset token: %s", token);
        sodium_memzero(token, sizeof(token));
    } else if (operation && !strcmp(operation, "provision") && first && pin && confirm && !extra) {
        result = s_auth.provision(first, pin, confirm);
    } else if (operation && !strcmp(operation, "change") && first && pin && confirm && !extra) {
        result = s_auth.change_pin(first, pin, confirm);
    } else {
        ESP_LOGI(TAG, "admin status | admin reset | admin provision <token> <new PIN> <repeat PIN> | admin change <current PIN> <new PIN> <repeat PIN>");
        return;
    }
    // Never echo submitted credentials, including on invalid commands.
    ESP_LOGI(TAG, "Administrator command result=%u", static_cast<unsigned>(result));
}

void console_task(void *)
{
    struct Input {
        int fd = -1;
        char line[192] = {};
        size_t used = 0;
        bool overflow = false;
    } inputs[2];
#if CONFIG_ESP_CONSOLE_UART
    // The boot logger can transmit without an installed UART driver. Install
    // buffered reception and route RX explicitly for the USB-to-UART bridge.
    const auto uart = static_cast<uart_port_t>(CONFIG_ESP_CONSOLE_UART_NUM);
    if (!uart_is_driver_installed(uart)) {
        uart_config_t config = {};
        config.baud_rate = CONFIG_ESP_CONSOLE_UART_BAUDRATE;
        config.data_bits = UART_DATA_8_BITS;
        config.parity = UART_PARITY_DISABLE;
        config.stop_bits = UART_STOP_BITS_1;
        config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
        config.source_clk = UART_SCLK_DEFAULT;
        const int tx = CONFIG_ESP_CONSOLE_UART_TX_GPIO >= 0 ? CONFIG_ESP_CONSOLE_UART_TX_GPIO : U0TXD_GPIO_NUM;
        const int rx = CONFIG_ESP_CONSOLE_UART_RX_GPIO >= 0 ? CONFIG_ESP_CONSOLE_UART_RX_GPIO : U0RXD_GPIO_NUM;
        if (uart_param_config(uart, &config) != ESP_OK ||
                uart_set_pin(uart, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK ||
                uart_driver_install(uart, 512, 0, 0, nullptr, 0) != ESP_OK) {
            ESP_LOGE(TAG, "Cannot initialize administrator UART console");
            s_console = nullptr;
            vTaskDelete(nullptr);
            return;
        }
    }
    uart_vfs_dev_use_driver(uart);
    char uart_path[24];
    snprintf(uart_path, sizeof(uart_path), "/dev/uart/%d", CONFIG_ESP_CONSOLE_UART_NUM);
    inputs[0].fd = open(uart_path, O_RDONLY | O_NONBLOCK);
#endif
#if CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG
    inputs[1].fd = open("/dev/usbserjtag", O_RDONLY | O_NONBLOCK);
#endif
    if (inputs[0].fd < 0 && inputs[1].fd < 0) {
        ESP_LOGE(TAG, "Cannot open administrator serial console");
        s_console = nullptr;
        vTaskDelete(nullptr);
        return;
    }
    ESP_LOGI(TAG, "Administrator serial console ready (admin commands)");
    for (;;) {
        for (auto &source : inputs) {
            if (source.fd < 0) continue;
            char input[64] = {};
            const int count = read(source.fd, input, sizeof(input));
            for (int i = 0; i < count; ++i) {
                const char ch = input[i];
                if (ch == '\n' || ch == '\r') {
                    if (!source.overflow && source.used != 0) {
                        source.line[source.used] = 0;
                        command(source.line);
                    }
                    sodium_memzero(source.line, sizeof(source.line));
                    source.used = 0;
                    source.overflow = false;
                } else if (ch != '\0') {
                    if (source.used + 1 < sizeof(source.line)) source.line[source.used++] = ch;
                    else source.overflow = true;
                }
            }
            sodium_memzero(input, sizeof(input));
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
}

bool crystal_admin_init()
{
    std::lock_guard<std::mutex> lock(s_mutex);
    if (s_initialized) return true;
    if (!crystal_crypto_ready()) return false;
    s_backend.seed();
    char token[crystal_admin::kTokenSize] = {};
    if (!s_auth.initialize(token)) return false; // Corrupt/unreadable NVS fails closed.
    s_initialized = true;
    if (token[0]) ESP_LOGW(TAG, "Single-use setup token: %s", token);
    sodium_memzero(token, sizeof(token));
#if CONFIG_CRYSTAL_ADMIN_RESET_GPIO2
    // Cold power-on only; ordinary reset must not accidentally reset credentials.
    if (esp_reset_reason() == ESP_RST_POWERON) {
        gpio_config_t config = {};
        config.pin_bit_mask = 1ULL << GPIO_NUM_2;
        config.mode = GPIO_MODE_INPUT;
        config.pull_up_en = GPIO_PULLUP_ENABLE;
        if (s_auth.provisioned() && gpio_config(&config) == ESP_OK && gpio_get_level(GPIO_NUM_2) == 0 &&
                s_auth.issue_reset_token(token) == crystal_admin::Result::Ok) {
            ESP_LOGW(TAG, "Single-use reset token: %s", token);
        }
        sodium_memzero(token, sizeof(token));
    }
#endif
    return true;
}

bool crystal_admin_console_start()
{
    return s_console != nullptr || xTaskCreate(console_task, "admin_console", 8192, nullptr, 2, &s_console) == pdPASS;
}
bool crystal_admin_provisioned() { std::lock_guard<std::mutex> lock(s_mutex); return s_auth.provisioned(); }
crystal_admin::Result crystal_admin_authenticate(const char *pin) { std::lock_guard<std::mutex> lock(s_mutex); return s_auth.authenticate(pin); }
unsigned crystal_admin_failures() { std::lock_guard<std::mutex> lock(s_mutex); return s_auth.failures(); }
unsigned crystal_admin_lockout_seconds() { std::lock_guard<std::mutex> lock(s_mutex); return s_auth.lockout_seconds(); }
bool crystal_admin_session_active() { std::lock_guard<std::mutex> lock(s_mutex); return s_auth.session_active(); }
bool crystal_admin_session_expired() { std::lock_guard<std::mutex> lock(s_mutex); return s_auth.session_expired(); }
void crystal_admin_touch() { std::lock_guard<std::mutex> lock(s_mutex); s_auth.touch(); }
void crystal_admin_sign_out() { std::lock_guard<std::mutex> lock(s_mutex); s_auth.sign_out(); }
