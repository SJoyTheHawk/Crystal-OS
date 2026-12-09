# Card Reader Code Guide

**Author:** Crystal OS Team  
**Created:** 2025-01-23  
**Status:** Implementation Reference  
**Related:** CARD_READER_DEVELOPMENT_PLAN.md, CARD_READER_DESIGN_GUIDE.md

## 1. Introduction

This guide provides concrete implementation patterns, code examples, and integration points for porting the HKU ITS Smartcard Reader from Python to C++ on ESP32-S3 Crystal OS. Follow this guide during implementation to maintain consistency with the original logic while leveraging ESP-IDF and Crystal OS APIs.

---

## 2. Project Structure

### 2.1 Component Layout

```
components/crystal_card_reader/
├── CMakeLists.txt
├── Kconfig
├── include/
│   ├── card_reader_app.hpp           # Main app class
│   ├── serial_card_reader.hpp        # UART serial handler
│   ├── time_gate.hpp                 # NTP sync gate
│   ├── hardware_control.hpp          # GPIO (interlock, LED, buzzer)
│   ├── config_manager.hpp            # NVS + JSON config
│   ├── access_list.hpp               # Access list parsing
│   ├── session_log.hpp               # Log file management
│   ├── authorizer.hpp                # Authorization logic
│   ├── sftp_client.hpp               # SFTP download/upload
│   ├── web_portal.hpp                # HTTPS admin portal
│   └── card_reader_ui.hpp            # LVGL UI
├── src/
│   ├── card_reader_app.cpp
│   ├── serial_card_reader.cpp
│   ├── time_gate.cpp
│   ├── hardware_control.cpp
│   ├── config_manager.cpp
│   ├── access_list.cpp
│   ├── session_log.cpp
│   ├── authorizer.cpp
│   ├── sftp_client.cpp
│   ├── web_portal.cpp
│   └── card_reader_ui.cpp
└── test/
    ├── test_authorizer.cpp           # Unit tests for auth logic
    ├── test_access_list.cpp
    └── test_session_log.cpp
```

### 2.2 CMakeLists.txt

```cmake
idf_component_register(
    SRCS
        "src/card_reader_app.cpp"
        "src/serial_card_reader.cpp"
        "src/time_gate.cpp"
        "src/hardware_control.cpp"
        "src/config_manager.cpp"
        "src/access_list.cpp"
        "src/session_log.cpp"
        "src/authorizer.cpp"
        "src/sftp_client.cpp"
        "src/web_portal.cpp"
        "src/card_reader_ui.cpp"
    INCLUDE_DIRS
        "include"
    REQUIRES
        crystal_app
        crystal_ui
        crystal_hal
        nvs_flash
        driver          # GPIO, UART
        esp_http_server # Web portal
        mbedtls         # TLS
        json            # cJSON
        fatfs           # Storage
        # libssh2 or custom SFTP
    PRIV_REQUIRES
        esp_timer
        esp_netif
)
```

---

## 3. Core Data Structures

### 3.1 Configuration Schema

**File:** `components/crystal_card_reader/include/config_manager.hpp`

```cpp
#pragma once

#include <string>
#include <memory>
#include "cJSON.h"

class ConfigManager {
public:
    struct Config {
        // Device identity
        std::string device_id;
        std::string room_name;
        std::string device_name;
        
        // Network
        std::string ntp_server;
        std::string sftp_host;
        uint16_t sftp_port;
        std::string sftp_username;
        std::string sftp_password;
        std::string sftp_private_key;
        std::string sftp_remote_root;
        std::string sftp_known_hosts;
        
        // Hardware
        int interlock_pin;
        int led_pin;
        int buzzer_pin;
        int serial_port;  // UART_NUM_1, UART_NUM_2
        
        // Web portal
        bool web_enabled;
        uint16_t web_port;
        std::string web_password_hash;
        
        // Options
        std::string language;  // "en", "zh-TW"
        bool led_enabled;
        bool debug;
    };
    
    ConfigManager();
    ~ConfigManager();
    
    bool load();
    bool save();
    bool validate(std::string *error = nullptr);
    
    const Config& config() const { return config_; }
    Config& mutable_config() { return config_; }
    
private:
    Config config_;
    
    bool loadFromNVS();
    bool saveToNVS();
    void setDefaults();
    bool validateRequired();
};
```

**File:** `components/crystal_card_reader/src/config_manager.cpp`

```cpp
#include "config_manager.hpp"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include <cstring>

static const char *TAG = "ConfigManager";
static const char *NVS_NAMESPACE = "card_reader";
static const char *NVS_KEY = "config_json";

ConfigManager::ConfigManager() {
    setDefaults();
}

ConfigManager::~ConfigManager() {}

void ConfigManager::setDefaults() {
    config_.device_id = "DEVICE_001";
    config_.room_name = "Lab";
    config_.device_name = "Equipment";
    config_.ntp_server = "stdtime.gov.hk";
    config_.sftp_host = "192.168.1.100";
    config_.sftp_port = 22;
    config_.sftp_username = "equipment";
    config_.sftp_remote_root = "/equipment";
    config_.interlock_pin = 4;
    config_.led_pin = 5;
    config_.buzzer_pin = 6;
    config_.serial_port = 1;  // UART_NUM_1
    config_.web_enabled = true;
    config_.web_port = 443;
    config_.language = "en";
    config_.led_enabled = true;
    config_.debug = false;
}

bool ConfigManager::load() {
    if (!loadFromNVS()) {
        ESP_LOGW(TAG, "Failed to load from NVS, using defaults");
        return false;
    }
    
    std::string error;
    if (!validate(&error)) {
        ESP_LOGE(TAG, "Config validation failed: %s", error.c_str());
        return false;
    }
    
    return true;
}

bool ConfigManager::loadFromNVS() {
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    
    // Get JSON string size
    size_t required_size;
    esp_err_t err = nvs_get_str(handle, NVS_KEY, nullptr, &required_size);
    if (err != ESP_OK) {
        nvs_close(handle);
        return false;
    }
    
    // Allocate and read
    char *json_str = (char*)malloc(required_size);
    err = nvs_get_str(handle, NVS_KEY, json_str, &required_size);
    nvs_close(handle);
    
    if (err != ESP_OK) {
        free(json_str);
        return false;
    }
    
    // Parse JSON
    cJSON *root = cJSON_Parse(json_str);
    free(json_str);
    
    if (!root) {
        ESP_LOGE(TAG, "Failed to parse config JSON");
        return false;
    }
    
    // Extract fields
    cJSON *device = cJSON_GetObjectItem(root, "device");
    if (device) {
        cJSON *item = cJSON_GetObjectItem(device, "id");
        if (item && item->valuestring) config_.device_id = item->valuestring;
        
        item = cJSON_GetObjectItem(device, "room_name");
        if (item && item->valuestring) config_.room_name = item->valuestring;
        
        item = cJSON_GetObjectItem(device, "device_name");
        if (item && item->valuestring) config_.device_name = item->valuestring;
    }
    
    cJSON *network = cJSON_GetObjectItem(root, "network");
    if (network) {
        cJSON *item = cJSON_GetObjectItem(network, "ntp_server");
        if (item && item->valuestring) config_.ntp_server = item->valuestring;
        
        item = cJSON_GetObjectItem(network, "sftp_host");
        if (item && item->valuestring) config_.sftp_host = item->valuestring;
        
        item = cJSON_GetObjectItem(network, "sftp_port");
        if (item) config_.sftp_port = item->valueint;
        
        item = cJSON_GetObjectItem(network, "sftp_username");
        if (item && item->valuestring) config_.sftp_username = item->valuestring;
        
        item = cJSON_GetObjectItem(network, "sftp_password");
        if (item && item->valuestring) config_.sftp_password = item->valuestring;
        
        item = cJSON_GetObjectItem(network, "sftp_remote_root");
        if (item && item->valuestring) config_.sftp_remote_root = item->valuestring;
    }
    
    cJSON *hardware = cJSON_GetObjectItem(root, "hardware");
    if (hardware) {
        cJSON *item = cJSON_GetObjectItem(hardware, "interlock_pin");
        if (item) config_.interlock_pin = item->valueint;
        
        item = cJSON_GetObjectItem(hardware, "led_pin");
        if (item) config_.led_pin = item->valueint;
        
        item = cJSON_GetObjectItem(hardware, "buzzer_pin");
        if (item) config_.buzzer_pin = item->valueint;
        
        item = cJSON_GetObjectItem(hardware, "serial_port");
        if (item) config_.serial_port = item->valueint;
    }
    
    cJSON *web = cJSON_GetObjectItem(root, "web");
    if (web) {
        cJSON *item = cJSON_GetObjectItem(web, "enabled");
        if (item) config_.web_enabled = cJSON_IsTrue(item);
        
        item = cJSON_GetObjectItem(web, "port");
        if (item) config_.web_port = item->valueint;
        
        item = cJSON_GetObjectItem(web, "password_hash");
        if (item && item->valuestring) config_.web_password_hash = item->valuestring;
    }
    
    cJSON_Delete(root);
    return true;
}

bool ConfigManager::save() {
    // Build JSON
    cJSON *root = cJSON_CreateObject();
    
    cJSON *device = cJSON_CreateObject();
    cJSON_AddStringToObject(device, "id", config_.device_id.c_str());
    cJSON_AddStringToObject(device, "room_name", config_.room_name.c_str());
    cJSON_AddStringToObject(device, "device_name", config_.device_name.c_str());
    cJSON_AddItemToObject(root, "device", device);
    
    cJSON *network = cJSON_CreateObject();
    cJSON_AddStringToObject(network, "ntp_server", config_.ntp_server.c_str());
    cJSON_AddStringToObject(network, "sftp_host", config_.sftp_host.c_str());
    cJSON_AddNumberToObject(network, "sftp_port", config_.sftp_port);
    cJSON_AddStringToObject(network, "sftp_username", config_.sftp_username.c_str());
    cJSON_AddStringToObject(network, "sftp_password", config_.sftp_password.c_str());
    cJSON_AddStringToObject(network, "sftp_remote_root", config_.sftp_remote_root.c_str());
    cJSON_AddItemToObject(root, "network", network);
    
    cJSON *hardware = cJSON_CreateObject();
    cJSON_AddNumberToObject(hardware, "interlock_pin", config_.interlock_pin);
    cJSON_AddNumberToObject(hardware, "led_pin", config_.led_pin);
    cJSON_AddNumberToObject(hardware, "buzzer_pin", config_.buzzer_pin);
    cJSON_AddNumberToObject(hardware, "serial_port", config_.serial_port);
    cJSON_AddItemToObject(root, "hardware", hardware);
    
    cJSON *web = cJSON_CreateObject();
    cJSON_AddBoolToObject(web, "enabled", config_.web_enabled);
    cJSON_AddNumberToObject(web, "port", config_.web_port);
    if (!config_.web_password_hash.empty()) {
        cJSON_AddStringToObject(web, "password_hash", config_.web_password_hash.c_str());
    }
    cJSON_AddItemToObject(root, "web", web);
    
    char *json_str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    
    if (!json_str) {
        return false;
    }
    
    // Write to NVS
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        free(json_str);
        return false;
    }
    
    err = nvs_set_str(handle, NVS_KEY, json_str);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    
    nvs_close(handle);
    free(json_str);
    
    return err == ESP_OK;
}

bool ConfigManager::validate(std::string *error) {
    if (config_.device_id.empty()) {
        if (error) *error = "Device ID required";
        return false;
    }
    
    if (config_.sftp_host.empty()) {
        if (error) *error = "SFTP host required";
        return false;
    }
    
    if (config_.sftp_port == 0 || config_.sftp_port > 65535) {
        if (error) *error = "Invalid SFTP port";
        return false;
    }
    
    if (config_.interlock_pin < 0 || config_.interlock_pin > 48) {
        if (error) *error = "Invalid interlock pin";
        return false;
    }
    
    return true;
}
```

### 3.2 Access List Structure

**File:** `components/crystal_card_reader/include/access_list.hpp`

```cpp
#pragma once

#include <string>
#include <vector>
#include <ctime>
#include "cJSON.h"

class AccessList {
public:
    struct User {
        std::string card_id;
        std::string name;
        bool is_admin;
        bool is_registered;
    };
    
    struct Booking {
        std::string card_id;
        time_t start_time;
        time_t end_time;
        std::string resource_id;
        bool blocked;
    };
    
    AccessList();
    ~AccessList();
    
    bool load(const std::string &path);
    bool isValid() const { return valid_; }
    time_t generationTime() const { return generation_time_; }
    
    const User* findUser(const std::string &card_id) const;
    const Booking* getCurrentBooking(const std::string &card_id, time_t now) const;
    const Booking* getNextBooking(time_t after) const;
    
    // For authorization logic
    std::vector<const Booking*> getAdjacentBookings(const std::string &card_id, time_t start) const;
    
private:
    cJSON *root_ = nullptr;
    std::vector<User> users_;
    std::vector<Booking> bookings_;
    time_t generation_time_ = 0;
    bool valid_ = false;
    
    bool parseUsers();
    bool parseBookings();
    bool validateStructure();
    static time_t parseTime(const char *time_str);
};
```

**Key Python references:**
- `json_read.py`: `readJsonFile()` lines 60-120
- `json_read.py`: `getCurrentBookingSession()` lines 180-220
- `json_read.py`: `getNextBookingSession()` lines 221-260

### 3.3 Session Log Structure

**File:** `components/crystal_card_reader/include/session_log.hpp`

```cpp
#pragma once

#include <string>
#include <vector>
#include <ctime>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

class SessionLog {
public:
    enum class EventType {
        CheckIn,
        CheckOut,
        AdminOverride,
    };
    
    struct Event {
        std::string card_id;
        EventType type;
        time_t timestamp;
    };
    
    SessionLog();
    ~SessionLog();
    
    bool load(const std::string &path);
    bool append(const Event &event);
    const Event* lastEvent() const;
    
    // Midnight rollover (called before each card action)
    bool rolloverMidnight(time_t now);
    
    // Archive management
    bool archive(const std::string &date);
    std::vector<std::string> listArchives(int days) const;
    
private:
    std::string path_;
    std::vector<Event> events_;
    SemaphoreHandle_t mutex_;
    
    bool readFromFile();
    bool writeToFile();
    static std::string dateString(time_t t);
};
```

**Key Python references:**
- `json_read.py`: `readLastDataFromLog()` lines 310-340
- `json_read.py`: `appendDataToLog()` lines 341-370
- `__init__.py`: Rollover logic lines 115-130 (before card action and upload)

---

## 4. Serial Communication

### 4.1 Serial Card Reader

**File:** `components/crystal_card_reader/include/serial_card_reader.hpp`

```cpp
#pragma once

#include <functional>
#include <string>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "driver/uart.h"

class SerialCardReader {
public:
    using CardCallback = std::function<void(const std::string &card_id)>;
    using ErrorCallback = std::function<void()>;
    
    SerialCardReader();
    ~SerialCardReader();
    
    bool initialize(uart_port_t port);
    void start(CardCallback card_cb, ErrorCallback error_cb);
    void stop();
    
private:
    uart_port_t port_;
    QueueHandle_t uart_queue_ = nullptr;
    TaskHandle_t task_ = nullptr;
    CardCallback card_callback_;
    ErrorCallback error_callback_;
    bool running_ = false;
    
    static void taskEntry(void *arg);
    void taskLoop();
    bool parseFrame(const char *line, std::string *card_id);
    uint8_t calculateChecksum(const char *data, size_t len);
};
```

**File:** `components/crystal_card_reader/src/serial_card_reader.cpp`

```cpp
#include "serial_card_reader.hpp"
#include "esp_log.h"
#include <cstring>

static const char *TAG = "SerialCard";

SerialCardReader::SerialCardReader() {}

SerialCardReader::~SerialCardReader() {
    stop();
}

bool SerialCardReader::initialize(uart_port_t port) {
    port_ = port;
    
    uart_config_t uart_config = {
        .baud_rate = 115200,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    
    esp_err_t err = uart_param_config(port_, &uart_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "UART config failed: %d", err);
        return false;
    }
    
    // Set pins (adjust for your board)
    err = uart_set_pin(port_, 17, 18, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "UART pin setup failed: %d", err);
        return false;
    }
    
    err = uart_driver_install(port_, 1024, 1024, 10, &uart_queue_, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "UART driver install failed: %d", err);
        return false;
    }
    
    return true;
}

void SerialCardReader::start(CardCallback card_cb, ErrorCallback error_cb) {
    card_callback_ = card_cb;
    error_callback_ = error_cb;
    running_ = true;
    
    xTaskCreate(taskEntry, "serial_card", 4096, this, 5, &task_);
}

void SerialCardReader::stop() {
    if (!running_) return;
    
    running_ = false;
    if (task_) {
        vTaskDelete(task_);
        task_ = nullptr;
    }
    
    uart_driver_delete(port_);
}

void SerialCardReader::taskEntry(void *arg) {
    auto *self = static_cast<SerialCardReader*>(arg);
    self->taskLoop();
}

void SerialCardReader::taskLoop() {
    char line[128];
    int line_pos = 0;
    
    while (running_) {
        uint8_t data[128];
        int len = uart_read_bytes(port_, data, sizeof(data), pdMS_TO_TICKS(100));
        
        if (len <= 0) continue;
        
        // Build line until newline
        for (int i = 0; i < len; i++) {
            if (data[i] == '\n' || data[i] == '\r') {
                if (line_pos > 0) {
                    line[line_pos] = '\0';
                    
                    // Parse frame
                    std::string card_id;
                    if (parseFrame(line, &card_id)) {
                        if (card_id == "-1") {
                            // Reader error
                            if (error_callback_) error_callback_();
                        } else {
                            // Valid card
                            if (card_callback_) card_callback_(card_id);
                        }
                    } else {
                        ESP_LOGW(TAG, "Invalid frame: %s", line);
                    }
                    
                    line_pos = 0;
                }
            } else if (line_pos < sizeof(line) - 1) {
                line[line_pos++] = data[i];
            }
        }
        
        // 2-second pause between reads (from Python)
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

bool SerialCardReader::parseFrame(const char *line, std::string *card_id) {
    // Frame format: c=<identifier><checksum><newline>
    // Example: c=1234567856
    
    if (strncmp(line, "c=", 2) != 0) {
        return false;
    }
    
    const char *data = line + 2;
    size_t len = strlen(data);
    
    if (len < 2) {
        return false;  // Need at least ID + checksum
    }
    
    // Last 2 chars are checksum (hex)
    char checksum_str[3] = {data[len-2], data[len-1], '\0'};
    uint8_t expected_checksum = (uint8_t)strtol(checksum_str, nullptr, 16);
    
    // Calculate checksum of prefix + ID
    uint8_t actual_checksum = calculateChecksum(line, len + 2 - 2);  // "c=" + ID
    
    if (actual_checksum != expected_checksum) {
        ESP_LOGW(TAG, "Checksum mismatch: expected %02X, got %02X", expected_checksum, actual_checksum);
        return false;
    }
    
    // Extract ID (everything except last 2 chars)
    *card_id = std::string(data, len - 2);
    return true;
}

uint8_t SerialCardReader::calculateChecksum(const char *data, size_t len) {
    uint8_t checksum = 0;
    for (size_t i = 0; i < len; i++) {
        checksum ^= (uint8_t)data[i];
    }
    return checksum;
}
```

**Python reference:** `rc522_sn.py` lines 1-114

---

## 5. Authorization Logic

### 5.1 Authorizer Class

**File:** `components/crystal_card_reader/include/authorizer.hpp`

```cpp
#pragma once

#include "access_list.hpp"
#include "session_log.hpp"

class Authorizer {
public:
    enum class Result {
        CheckIn,
        CheckOut,
        AdminOverride,
        WalkIn,
        Rejected_Unregistered,
        Rejected_Blocked,
        Rejected_Reserved,
        Rejected_Busy,
        Rejected_InvalidState,
    };
    
    Authorizer();
    
    Result authorize(const std::string &card_id, time_t now,
                    const AccessList &list, SessionLog &log);
    
private:
    Result handleIdleState(const std::string &card_id, time_t now,
                          const AccessList &list, SessionLog &log);
    Result handleOccupiedState(const std::string &card_id, time_t now,
                              const AccessList &list, SessionLog &log);
    
    static constexpr int kGracePeriodSeconds = 900;  // 15 minutes
};
```

**File:** `components/crystal_card_reader/src/authorizer.cpp`

```cpp
#include "authorizer.hpp"
#include "esp_log.h"

static const char *TAG = "Authorizer";

Authorizer::Authorizer() {}

Authorizer::Result Authorizer::authorize(const std::string &card_id, time_t now,
                                         const AccessList &list, SessionLog &log) {
    // Check user registration
    const AccessList::User *user = list.findUser(card_id);
    if (!user || !user->is_registered) {
        return Result::Rejected_Unregistered;
    }
    
    // Get current state from log
    const SessionLog::Event *last_event = log.lastEvent();
    
    if (!last_event || last_event->type == SessionLog::EventType::CheckOut) {
        // Idle state: no active session
        return handleIdleState(card_id, now, list, log);
    } else {
        // Occupied state: active session exists
        return handleOccupiedState(card_id, now, list, log);
    }
}

Authorizer::Result Authorizer::handleIdleState(const std::string &card_id, time_t now,
                                               const AccessList &list, SessionLog &log) {
    const AccessList::User *user = list.findUser(card_id);
    
    // Admin always allowed
    if (user->is_admin) {
        SessionLog::Event event{card_id, SessionLog::EventType::AdminOverride, now};
        if (log.append(event)) {
            return Result::AdminOverride;
        } else {
            return Result::Rejected_InvalidState;
        }
    }
    
    // Check for current booking
    const AccessList::Booking *current_booking = list.getCurrentBooking(card_id, now);
    
    if (current_booking) {
        // User has a booking that covers current time
        if (current_booking->blocked) {
            return Result::Rejected_Blocked;
        }
        
        SessionLog::Event event{card_id, SessionLog::EventType::CheckIn, now};
        if (log.append(event)) {
            return Result::CheckIn;
        } else {
            return Result::Rejected_InvalidState;
        }
    }
    
    // No booking: check if walk-in allowed
    // Walk-in rejected if someone else's booking within grace period
    const AccessList::Booking *next_booking = list.getNextBooking(now);
    if (next_booking && (next_booking->start_time - now) < kGracePeriodSeconds) {
        return Result::Rejected_Reserved;
    }
    
    // Walk-in allowed
    SessionLog::Event event{card_id, SessionLog::EventType::CheckIn, now};
    if (log.append(event)) {
        return Result::WalkIn;
    } else {
        return Result::Rejected_InvalidState;
    }
}

Authorizer::Result Authorizer::handleOccupiedState(const std::string &card_id, time_t now,
                                                   const AccessList &list, SessionLog &log) {
    const AccessList::User *user = list.findUser(card_id);
    const SessionLog::Event *last_event = log.lastEvent();
    
    if (last_event->card_id == card_id) {
        // Same user: check out
        SessionLog::Event event{card_id, SessionLog::EventType::CheckOut, now};
        if (log.append(event)) {
            return Result::CheckOut;
        } else {
            return Result::Rejected_InvalidState;
        }
    }
    
    // Different user
    if (!user->is_admin) {
        // Non-admin cannot override
        return Result::Rejected_Busy;
    }
    
    // Admin override: check out previous user, check in admin
    // Checkout time is 1 second before override (bounded by check-in)
    time_t checkout_time = now - 1;
    if (checkout_time < last_event->timestamp) {
        checkout_time = last_event->timestamp;
    }
    
    SessionLog::Event checkout_event{last_event->card_id, SessionLog::EventType::CheckOut, checkout_time};
    if (!log.append(checkout_event)) {
        return Result::Rejected_InvalidState;
    }
    
    SessionLog::Event checkin_event{card_id, SessionLog::EventType::AdminOverride, now};
    if (!log.append(checkin_event)) {
        // Partial failure: previous user checked out, but admin checkin failed
        // Log is now inconsistent (checked out but no new checkin)
        ESP_LOGE(TAG, "Admin override partial failure!");
        return Result::Rejected_InvalidState;
    }
    
    return Result::AdminOverride;
}
```

**Python reference:** `json_read.py` `cardReadHandle()` lines 450-650 (entire authorization flow)

---

## 6. Hardware Control

### 6.1 GPIO Control

**File:** `components/crystal_card_reader/include/hardware_control.hpp`

```cpp
#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"

class HardwareControl {
public:
    HardwareControl();
    ~HardwareControl();
    
    bool initialize(int interlock_pin, int led_pin, int buzzer_pin, bool led_enabled);
    
    // Interlock (active-low: LOW = ON, HIGH = OFF)
    void interlockOn();
    void interlockOff();
    
    // LED
    void ledOn();
    void ledOff();
    void ledFlash(uint32_t period_ms, int count);  // -1 = infinite
    
    // Buzzer
    void tone();           // Success beep (200 ms)
    void errorSequence();  // Failure pattern (3× 100ms beeps)
    
private:
    int interlock_pin_;
    int led_pin_;
    int buzzer_pin_;
    bool led_enabled_;
    
    TaskHandle_t led_task_ = nullptr;
    bool led_flashing_ = false;
    uint32_t led_period_ms_;
    int led_count_;
    
    static void ledTaskEntry(void *arg);
    void ledTaskLoop();
};
```

**File:** `components/crystal_card_reader/src/hardware_control.cpp`

```cpp
#include "hardware_control.hpp"
#include "esp_log.h"

static const char *TAG = "Hardware";

HardwareControl::HardwareControl() {}

HardwareControl::~HardwareControl() {
    ledOff();
    if (led_task_) {
        led_flashing_ = false;
        vTaskDelete(led_task_);
    }
}

bool HardwareControl::initialize(int interlock_pin, int led_pin, int buzzer_pin, bool led_enabled) {
    interlock_pin_ = interlock_pin;
    led_pin_ = led_pin;
    buzzer_pin_ = buzzer_pin;
    led_enabled_ = led_enabled;
    
    // Configure GPIO
    gpio_config_t io_conf = {};
    io_conf.intr_type = GPIO_INTR_DISABLE;
    io_conf.mode = GPIO_MODE_OUTPUT;
    io_conf.pin_bit_mask = (1ULL << interlock_pin) | (1ULL << led_pin) | (1ULL << buzzer_pin);
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE;
    io_conf.pull_up_en = GPIO_PULLUP_DISABLE;
    gpio_config(&io_conf);
    
    // Initial states
    interlockOff();
    ledOff();
    gpio_set_level((gpio_num_t)buzzer_pin_, 0);
    
    return true;
}

void HardwareControl::interlockOn() {
    gpio_set_level((gpio_num_t)interlock_pin_, 0);  // Active-low
    ESP_LOGI(TAG, "Interlock ON");
}

void HardwareControl::interlockOff() {
    gpio_set_level((gpio_num_t)interlock_pin_, 1);  // Active-low
    ESP_LOGI(TAG, "Interlock OFF");
}

void HardwareControl::ledOn() {
    if (!led_enabled_) return;
    
    if (led_task_) {
        led_flashing_ = false;
        vTaskDelete(led_task_);
        led_task_ = nullptr;
    }
    
    gpio_set_level((gpio_num_t)led_pin_, 1);
}

void HardwareControl::ledOff() {
    if (!led_enabled_) return;
    
    if (led_task_) {
        led_flashing_ = false;
        vTaskDelete(led_task_);
        led_task_ = nullptr;
    }
    
    gpio_set_level((gpio_num_t)led_pin_, 0);
}

void HardwareControl::ledFlash(uint32_t period_ms, int count) {
    if (!led_enabled_) return;
    
    if (led_task_) {
        led_flashing_ = false;
        vTaskDelete(led_task_);
        led_task_ = nullptr;
    }
    
    led_period_ms_ = period_ms;
    led_count_ = count;
    led_flashing_ = true;
    
    xTaskCreate(ledTaskEntry, "led_flash", 2048, this, 3, &led_task_);
}

void HardwareControl::ledTaskEntry(void *arg) {
    auto *self = static_cast<HardwareControl*>(arg);
    self->ledTaskLoop();
}

void HardwareControl::ledTaskLoop() {
    int flashes = 0;
    
    while (led_flashing_ && (led_count_ < 0 || flashes < led_count_)) {
        gpio_set_level((gpio_num_t)led_pin_, 1);
        vTaskDelay(pdMS_TO_TICKS(led_period_ms_ / 2));
        
        gpio_set_level((gpio_num_t)led_pin_, 0);
        vTaskDelay(pdMS_TO_TICKS(led_period_ms_ / 2));
        
        flashes++;
    }
    
    led_flashing_ = false;
    led_task_ = nullptr;
    vTaskDelete(NULL);
}

void HardwareControl::tone() {
    // Success beep: 200 ms
    gpio_set_level((gpio_num_t)buzzer_pin_, 1);
    vTaskDelay(pdMS_TO_TICKS(200));
    gpio_set_level((gpio_num_t)buzzer_pin_, 0);
}

void HardwareControl::errorSequence() {
    // Failure pattern: 3× 100ms beeps with 100ms gaps
    for (int i = 0; i < 3; i++) {
        gpio_set_level((gpio_num_t)buzzer_pin_, 1);
        vTaskDelay(pdMS_TO_TICKS(100));
        gpio_set_level((gpio_num_t)buzzer_pin_, 0);
        
        if (i < 2) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
    }
}
```

**Python reference:** `gpio.py` lines 1-120

---

## 7. Main App Integration

### 7.1 CardReaderApp Class

**File:** `components/crystal_card_reader/include/card_reader_app.hpp`

```cpp
#pragma once

#include "crystal_app.hpp"
#include "config_manager.hpp"
#include "serial_card_reader.hpp"
#include "time_gate.hpp"
#include "hardware_control.hpp"
#include "access_list.hpp"
#include "session_log.hpp"
#include "authorizer.hpp"
#include "card_reader_ui.hpp"

class CardReaderApp : public CrystalApp {
public:
    CardReaderApp();
    ~CardReaderApp() override;
    
protected:
    bool onCreate() override;
    bool onPause() override;
    bool onResume() override;
    bool onDestroy() override;
    bool onBack() override;
    
private:
    ConfigManager config_;
    SerialCardReader serial_;
    TimeGate time_gate_;
    HardwareControl hardware_;
    AccessList access_list_;
    SessionLog session_log_;
    Authorizer authorizer_;
    CardReaderUI ui_;
    
    bool initialized_ = false;
    std::string last_card_id_;
    time_t last_card_time_ = 0;
    
    void onTimeReady();
    void onCardPresented(const std::string &card_id);
    void onCardError();
    void handleAuthorizationResult(Authorizer::Result result, const std::string &card_id);
    void refreshSessionDisplay();
    
    // Background tasks
    void startDownloadTask();
    void startUploadTask();
    void startRefreshTask();
    
    static void downloadTaskEntry(void *arg);
    static void uploadTaskEntry(void *arg);
    static void refreshTaskEntry(void *arg);
    
    TaskHandle_t download_task_ = nullptr;
    TaskHandle_t upload_task_ = nullptr;
    TaskHandle_t refresh_task_ = nullptr;
};
```

### 7.2 onCreate Implementation

**File:** `components/crystal_card_reader/src/card_reader_app.cpp`

```cpp
#include "card_reader_app.hpp"
#include "esp_log.h"

static const char *TAG = "CardReader";

CardReaderApp::CardReaderApp() {}

CardReaderApp::~CardReaderApp() {}

bool CardReaderApp::onCreate() {
    ESP_LOGI(TAG, "Card Reader onCreate");
    
    // 1. Load configuration
    if (!config_.load()) {
        ESP_LOGE(TAG, "Failed to load configuration");
        // Show error screen (TODO)
        return false;
    }
    
    // 2. Initialize hardware
    const auto &cfg = config_.config();
    if (!hardware_.initialize(cfg.interlock_pin, cfg.led_pin, cfg.buzzer_pin, cfg.led_enabled)) {
        ESP_LOGE(TAG, "Hardware initialization failed");
        return false;
    }
    
    hardware_.interlockOff();
    hardware_.ledFlash(500, -1);  // Flash during startup
    
    // 3. Initialize UI
    ui_.initialize(root(), cfg.room_name, cfg.device_name);
    ui_.showStartupProgress(0, 10);
    
    // 4. Initialize serial
    if (!serial_.initialize((uart_port_t)cfg.serial_port)) {
        ESP_LOGE(TAG, "Serial initialization failed");
        return false;
    }
    
    serial_.start(
        [this](const std::string &id) { onCardPresented(id); },
        [this]() { onCardError(); }
    );
    
    // 5. Start time gate (NTP sync)
    time_gate_.start(cfg.ntp_server, [this]() { onTimeReady(); });
    
    return true;
}

void CardReaderApp::onTimeReady() {
    ESP_LOGI(TAG, "Time synchronized, initializing session");
    
    // 1. Load session log
    if (!session_log_.load("/storage/accesslog.json")) {
        ESP_LOGW(TAG, "No existing log, creating new");
        // Create empty log file
    }
    
    // 2. Roll over midnight if needed
    session_log_.rolloverMidnight(time(nullptr));
    
    // 3. Restore hardware state from log
    const SessionLog::Event *last = session_log_.lastEvent();
    if (last && last->type != SessionLog::EventType::CheckOut) {
        hardware_.interlockOn();
    } else {
        hardware_.interlockOff();
    }
    
    // 4. Update UI
    refreshSessionDisplay();
    hardware_.ledOn();
    hardware_.tone();
    
    // 5. Start background tasks
    startDownloadTask();
    startUploadTask();
    startRefreshTask();
    
    // 6. Start web portal (if enabled)
    // TODO
    
    initialized_ = true;
    ESP_LOGI(TAG, "Card reader ready");
}

void CardReaderApp::onCardPresented(const std::string &card_id) {
    if (!initialized_) {
        ui_.showCardFeedback("Time not synchronized", false);
        return;
    }
    
    // Duplicate suppression (10 seconds)
    time_t now = time(nullptr);
    if (now - last_card_time_ < 10 && card_id == last_card_id_) {
        return;
    }
    last_card_time_ = now;
    last_card_id_ = card_id;
    
    // Roll over midnight before authorization
    session_log_.rolloverMidnight(now);
    
    // Load access list
    if (!access_list_.load("/storage/accesslist.json") || !access_list_.isValid()) {
        ui_.showCardFeedback("Access list unavailable", false);
        hardware_.errorSequence();
        return;
    }
    
    // Authorize
    Authorizer::Result result = authorizer_.authorize(card_id, now, access_list_, session_log_);
    handleAuthorizationResult(result, card_id);
}

void CardReaderApp::handleAuthorizationResult(Authorizer::Result result, const std::string &card_id) {
    switch (result) {
        case Authorizer::Result::CheckIn:
            hardware_.interlockOn();
            hardware_.tone();
            ui_.showCardFeedback("Session started", true);
            break;
            
        case Authorizer::Result::CheckOut:
            hardware_.interlockOff();
            hardware_.tone();
            ui_.showCardFeedback("Session ended", true);
            break;
            
        case Authorizer::Result::AdminOverride:
            hardware_.interlockOn();
            hardware_.tone();
            ui_.showCardFeedback("Admin override", true);
            break;
            
        case Authorizer::Result::WalkIn:
            hardware_.interlockOn();
            hardware_.tone();
            ui_.showCardFeedback("Walk-in session started", true);
            break;
            
        case Authorizer::Result::Rejected_Unregistered:
            hardware_.errorSequence();
            ui_.showCardFeedback("Card not registered", false);
            break;
            
        case Authorizer::Result::Rejected_Blocked:
            hardware_.errorSequence();
            ui_.showCardFeedback("Time slot blocked", false);
            break;
            
        case Authorizer::Result::Rejected_Reserved:
            hardware_.errorSequence();
            ui_.showCardFeedback("Reserved - check schedule", false);
            break;
            
        case Authorizer::Result::Rejected_Busy:
            hardware_.errorSequence();
            ui_.showCardFeedback("Equipment in use", false);
            break;
            
        case Authorizer::Result::Rejected_InvalidState:
            hardware_.errorSequence();
            ui_.showCardFeedback("System error - contact admin", false);
            break;
    }
    
    refreshSessionDisplay();
}

void CardReaderApp::refreshSessionDisplay() {
    // Read current state from log
    const SessionLog::Event *last = session_log_.lastEvent();
    time_t now = time(nullptr);
    
    if (!last || last->type == SessionLog::EventType::CheckOut) {
        // Idle state
        ui_.setIdleState();
        
        // Show next booking
        const AccessList::Booking *next = access_list_.getNextBooking(now);
        if (next) {
            ui_.setNextBooking(next->start_time);
        }
    } else {
        // Active session
        // Find booking for this user
        const AccessList::Booking *booking = access_list_.getCurrentBooking(last->card_id, last->timestamp);
        
        if (booking) {
            // Booked session
            ui_.setRunningState(booking->end_time);
            
            // Next booking after this one
            const AccessList::Booking *next = access_list_.getNextBooking(booking->end_time);
            if (next) {
                ui_.setNextBooking(next->start_time);
            }
        } else {
            // Walk-in or admin
            const AccessList::Booking *next = access_list_.getNextBooking(last->timestamp);
            
            if (last->type == SessionLog::EventType::AdminOverride) {
                ui_.setAdminState(next ? next->start_time : 0);
            } else {
                ui_.setWalkinState(next ? next->start_time : 0);
            }
        }
        
        // Check for overtime
        if (booking && now > booking->end_time) {
            ui_.setOvertimeState();
        }
    }
}

bool CardReaderApp::onPause() {
    // Not used in kiosk mode
    return true;
}

bool CardReaderApp::onResume() {
    // Not used in kiosk mode
    return true;
}

bool CardReaderApp::onDestroy() {
    // Stop all tasks
    if (download_task_) vTaskDelete(download_task_);
    if (upload_task_) vTaskDelete(upload_task_);
    if (refresh_task_) vTaskDelete(refresh_task_);
    
    serial_.stop();
    hardware_.interlockOff();
    hardware_.ledOff();
    
    return true;
}

bool CardReaderApp::onBack() {
    // No back action in kiosk mode
    return true;
}
```

---

## 8. Build Integration

### 8.1 Register with Shell

**File:** `main/main.cpp`

```cpp
#ifdef CONFIG_CRYSTAL_MODE_KIOSK
#include "card_reader_app.hpp"
#endif

void registerApps(CrystalShell &shell) {
#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    if (strcmp(CONFIG_CRYSTAL_KIOSK_APP, "card_reader") == 0) {
        shell.registerAppFactory("card_reader", []() -> CrystalApp* {
            return new CardReaderApp();
        });
    }
#endif
}
```

---

## 9. Testing

### 9.1 Unit Test Example

**File:** `components/crystal_card_reader/test/test_authorizer.cpp`

```cpp
#include "unity.h"
#include "authorizer.hpp"
#include "access_list.hpp"
#include "session_log.hpp"
#include <ctime>

TEST_CASE("Walk-in check-in allowed when no reservations", "[authorizer]") {
    Authorizer auth;
    AccessList list;
    SessionLog log;
    
    // Setup: empty log (idle), user registered but no bookings
    // ... mock data setup
    
    time_t now = time(nullptr);
    auto result = auth.authorize("1234567890", now, list, log);
    
    TEST_ASSERT_EQUAL(Authorizer::Result::WalkIn, result);
}

TEST_CASE("Check-in rejected when reserved within 15 min", "[authorizer]") {
    // ... test logic
}

TEST_CASE("Admin override kicks out current user", "[authorizer]") {
    // ... test logic
}
```

---

## 10. Summary

**Implementation checklist:**

Phase 1: Core structures
- [ ] ConfigManager (NVS + JSON)
- [ ] AccessList (parse, query)
- [ ] SessionLog (read, append, rollover)

Phase 2: Hardware
- [ ] SerialCardReader (UART, frame parsing)
- [ ] HardwareControl (GPIO interlock, LED, buzzer)
- [ ] TimeGate (NTP sync)

Phase 3: Logic
- [ ] Authorizer (port Python auth rules)
- [ ] Unit tests for all authorization scenarios

Phase 4: UI
- [ ] CardReaderUI (LVGL, square display layout)
- [ ] State-specific screens (idle, running, overtime)

Phase 5: Integration
- [ ] CardReaderApp (wire all components)
- [ ] Background tasks (download, upload, refresh)
- [ ] Web portal (Phase 7 from development plan)

Phase 6: Testing
- [ ] Hardware test (serial, GPIO)
- [ ] Authorization test (all scenarios)
- [ ] 24-hour soak test

**Code volume estimate:**
- Configuration: ~500 lines
- Access list: ~400 lines
- Session log: ~400 lines
- Serial: ~200 lines
- Hardware control: ~200 lines
- Authorizer: ~400 lines
- UI: ~600 lines
- Main app: ~500 lines
- SFTP client: ~600 lines (Phase 6)
- Web portal: ~800 lines (Phase 7)
- **Total: ~4,600 lines**

**Next steps:**
1. Implement core data structures (Config, AccessList, SessionLog)
2. Write unit tests for authorization logic
3. Port authorization rules from Python
4. Integrate with hardware
5. Build UI for square display
6. Add SFTP and web portal

---

**End of Code Guide**
