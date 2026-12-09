# Card Reader Development Plan

**Author:** Crystal OS Team  
**Created:** 2025-01-23  
**Status:** Development Roadmap

## 1. Executive Summary

This document outlines the plan to port the HKU ITS Smartcard Reader from Python (Raspberry Pi) to C++ (ESP32-S3 Crystal OS). The card reader will run in **kiosk mode** as a single-purpose equipment controller, integrating with Crystal OS's HAL and system services while maintaining the same authorization logic and operational flow.

**Key Requirements:**
- Serial communication with ESP32 card reader module (115200 baud)
- SFTP client for access list downloads and log uploads
- NTP time synchronization (gate for all operations)
- GPIO control for equipment interlock, LED, buzzer
- Local authorization with booking logic
- Web portal for admin configuration
- 30-day log archival with scheduled uploads

**Target Platform:**
- ESP32-S3 with 8MB PSRAM
- Square 480x480 RGB LCD
- Kiosk mode deployment (see DUAL_MODE_SYSTEM_ARCHITECTURE.md)

---

## 2. Architecture Overview

### 2.1 System Stack

```
┌─────────────────────────────────────────────┐
│         Card Reader App (C++)               │
│  ┌─────────┬─────────┬──────────┬────────┐ │
│  │ Serial  │  SFTP   │   GPIO   │  Web   │ │
│  │ Handler │ Client  │ Control  │ Portal │ │
│  └─────────┴─────────┴──────────┴────────┘ │
│  ┌──────────────────────────────────────┐  │
│  │   Authorization & Session Logic      │  │
│  └──────────────────────────────────────┘  │
│  ┌──────────────────────────────────────┐  │
│  │        UI (LVGL via CrystalUI)       │  │
│  └──────────────────────────────────────┘  │
└─────────────────────────────────────────────┘
              ↓ CrystalApp API
┌─────────────────────────────────────────────┐
│          Crystal OS (Shell + HAL)           │
│  - Network (WiFi, NTP, HTTP)                │
│  - Storage (NVS, FAT)                       │
│  - Display (LVGL, touch, buttons)           │
│  - Settings overlay                         │
└─────────────────────────────────────────────┘
              ↓ ESP-IDF
┌─────────────────────────────────────────────┐
│   Hardware (ESP32-S3, UART, GPIO, WiFi)     │
└─────────────────────────────────────────────┘
```

### 2.2 Component Mapping: Python → C++

| Python Module | Purpose | ESP32 Replacement |
|---------------|---------|-------------------|
| `rc522_sn.py` | Serial frame receiver | ESP-IDF UART driver |
| `sftp.py` | SSH/SFTP file transfer | `esp_vfs` + `libssh2` or custom SFTP |
| `utilities.py` | NTP + system clock | Crystal HAL time service (esp_sntp) |
| `gpio.py` | Hardware outputs | ESP-IDF GPIO driver |
| `panel_ui_qt.py` | Qt GUI | LVGL via CrystalUI |
| `json_read.py` | Authorization logic | C++ port (direct translation) |
| `action_handle.py` | Background workers | FreeRTOS tasks |
| `web_portal.py` | HTTPS server | `esp_http_server` + mbedTLS |
| `loadinifile.py` | INI configuration | NVS + JSON config |
| `nvs` (implicit) | Settings storage | ESP-IDF NVS |

### 2.3 Threading Model

**Python (original):**
- GUI thread (Qt event loop)
- Serial thread (blocking readline)
- Worker threads (NTP, SFTP, GPIO refresh)

**ESP32 (target):**
- LVGL task (GUI rendering, timers)
- Serial task (UART event queue)
- SFTP task (access list download/log upload)
- GPIO task (interlock state refresh, LED/buzzer control)
- HTTP server task (web portal)

**Synchronization:**
- Use FreeRTOS mutexes for shared state (session, log file)
- Use message queues for card events → authorization
- Use LVGL thread-safe calls for UI updates from background tasks

---

## 3. Development Phases

### Phase 0: Prerequisites (Week 1)
**Goal:** Set up kiosk mode infrastructure

**Tasks:**
1. Implement kiosk mode in `crystal_shell` (see DUAL_MODE_SYSTEM_ARCHITECTURE.md §4.1)
2. Add Kconfig options for kiosk deployment
3. Create `components/crystal_card_reader` skeleton
4. Set up build configuration for card reader kiosk mode
5. Test: Device boots directly into blank card reader app

**Deliverables:**
- `sdkconfig.cardreader` with kiosk mode enabled
- `components/crystal_card_reader/CMakeLists.txt`
- `CardReaderApp` class inheriting from `CrystalApp`
- Successful boot to "Card Reader - Coming Soon" screen

**Dependencies:**
- None (can proceed immediately)

---

### Phase 1: Serial Communication (Week 2)
**Goal:** Receive and parse card frames from ESP32 reader module

**Python Reference:**
- `rc522_sn.py` lines 1-114 (MFRC class, serial reading)
- Protocol: `c=<identifier><checksum><newline>`

**Tasks:**
1. Configure UART port (115200 baud, 8N1)
   ```cpp
   uart_config_t uart_config = {
       .baud_rate = 115200,
       .data_bits = UART_DATA_8_BITS,
       .parity = UART_PARITY_DISABLE,
       .stop_bits = UART_STOP_BITS_1,
       .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
   };
   uart_param_config(UART_NUM_1, &uart_config);
   uart_driver_install(UART_NUM_1, 1024, 1024, 10, &uart_queue, 0);
   ```

2. Create `SerialCardReader` class:
   ```cpp
   class SerialCardReader {
   public:
       using CardCallback = std::function<void(const std::string &card_id)>;
       using ErrorCallback = std::function<void()>;
       
       void start(CardCallback card_cb, ErrorCallback error_cb);
       void stop();
       
   private:
       static void uart_task(void *arg);
       bool parse_frame(const char *line, std::string *card_id);
       uint8_t calculate_checksum(const char *data, size_t len);
       
       TaskHandle_t task_ = nullptr;
       QueueHandle_t uart_queue_ = nullptr;
       CardCallback card_callback_;
       ErrorCallback error_callback_;
   };
   ```

3. Implement frame parsing with checksum verification
4. Add duplicate card suppression (10-second window)
5. Test with mock UART data

**Deliverables:**
- `SerialCardReader` class in `serial_card_reader.cpp`
- Unit test with simulated card frames
- UI shows card ID when card presented (no authorization yet)

**Dependencies:**
- Phase 0 complete

---

### Phase 2: Time Synchronization Gate (Week 2-3)
**Goal:** NTP sync before accepting any card presentations

**Python Reference:**
- `utilities.py` lines 1-50 (NTP functions)
- `__init__.py` lines 223-234 (initAction, NTP retry loop)
- Flow: 10 attempts, 30-second retry, persistent UI feedback

**Tasks:**
1. Integrate Crystal HAL time service:
   ```cpp
   class TimeGate {
   public:
       using ReadyCallback = std::function<void()>;
       
       void start(ReadyCallback ready_cb);
       bool is_synchronized() const;
       time_t now() const;
       
   private:
       static void sync_task(void *arg);
       bool attempt_ntp_sync();
       
       bool synchronized_ = false;
       ReadyCallback ready_callback_;
   };
   ```

2. Use Crystal HAL's `crystal_hal::syncTime()` with custom NTP server
3. Display persistent startup message during sync attempts
4. Gate card presentations: reject with "Time not synchronized" until ready
5. Store successful sync timestamp in RAM

**Deliverables:**
- `TimeGate` class integrated with Crystal HAL
- UI shows sync progress (attempt X/10)
- Card presentations gated until time ready
- NTP server configurable (default: stdtime.gov.hk)

**Dependencies:**
- Phase 0 complete
- Phase 1 optional (can test independently)

---

### Phase 3: GPIO Hardware Control (Week 3)
**Goal:** Interlock relay, LED, buzzer outputs

**Python Reference:**
- `gpio.py` lines 1-120 (gpio class)
- Interlock: active-low (LOW = ON, HIGH = OFF)
- LED: solid ON when ready, flash during startup
- Buzzer: success tone (200ms), error sequence

**Tasks:**
1. Create `HardwareControl` class:
   ```cpp
   class HardwareControl {
   public:
       void initialize(int interlock_pin, int led_pin, int buzzer_pin);
       
       void interlock_on();   // Equipment powered
       void interlock_off();  // Equipment unpowered
       
       void led_on();
       void led_off();
       void led_flash(uint32_t period_ms, int count); // -1 = infinite
       
       void tone();           // Success beep
       void error_sequence(); // Failure pattern
       
   private:
       static void led_task(void *arg);
       int interlock_pin_, led_pin_, buzzer_pin_;
       TaskHandle_t led_task_handle_ = nullptr;
   };
   ```

2. Configure GPIO pins via NVS config
3. Implement active-low interlock logic
4. Add LED flash task (FreeRTOS task + timer)
5. Test: interlock ON/OFF cycles, LED patterns, buzzer tones

**Deliverables:**
- `HardwareControl` class in `hardware_control.cpp`
- GPIO pins configurable in settings
- UI buttons to test each output (debug mode)

**Dependencies:**
- Phase 0 complete

---

### Phase 4: Configuration Management (Week 4)
**Goal:** Replace INI files with NVS + JSON config

**Python Reference:**
- `loadinifile.py` (typed INI validation)
- `default_param.py` (default values)
- Settings: RoomName, DeviceName, ID, NTPServer, SFTP credentials, GPIO pins, etc.

**Tasks:**
1. Define JSON config schema:
   ```json
   {
       "device": {
           "id": "LAB_A_001",
           "room_name": "Electronics Lab A",
           "device_name": "3D Printer"
       },
       "network": {
           "ntp_server": "stdtime.gov.hk",
           "sftp_host": "192.168.1.100",
           "sftp_port": 22,
           "sftp_account": "equipment",
           "sftp_remote_root": "/equipment",
           "sftp_known_hosts": "/storage/known_hosts"
       },
       "hardware": {
           "interlock_pin": 4,
           "led_pin": 5,
           "buzzer_pin": 6,
           "serial_port": 1
       },
       "web": {
           "enabled": true,
           "port": 443,
           "admin_password_hash": "..."
       }
   }
   ```

2. Create `ConfigManager` class:
   ```cpp
   class ConfigManager {
   public:
       bool load();
       bool save();
       bool validate();
       
       const std::string& device_id() const;
       const std::string& room_name() const;
       // ... getters for all settings
       
   private:
       cJSON *config_ = nullptr;
       bool load_from_nvs();
       bool load_defaults();
   };
   ```

3. Store config in NVS as JSON blob
4. Provide factory defaults
5. Web portal can edit config (Phase 7 integration)

**Deliverables:**
- `ConfigManager` class in `config_manager.cpp`
- Default config loaded on first boot
- Settings overlay shows device info (read-only for now)

**Dependencies:**
- Phase 0 complete

---

### Phase 5: Access List & Authorization Logic (Week 5-6)
**Goal:** Port Python authorization logic to C++

**Python Reference:**
- `json_read.py` lines 1-450 (entire file)
- Key functions:
  - `readJsonFile()` — load access list
  - `readLastDataFromLog()` — get last session event
  - `getStatusFromLog()` — determine current state
  - `cardReadHandle()` — authorization decision
  - `getCurrentBookingSession()`, `getNextBookingSession()` — booking lookup
  - `findBookingSession()` — match session to booking

**Tasks:**
1. Create `AccessList` class:
   ```cpp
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
       
       bool load(const std::string &path);
       bool is_valid() const;
       time_t generation_time() const;
       
       const User* find_user(const std::string &card_id) const;
       const Booking* get_current_booking(const std::string &card_id, time_t now) const;
       const Booking* get_next_booking(time_t after) const;
       
   private:
       cJSON *data_ = nullptr;
       std::vector<User> users_;
       std::vector<Booking> bookings_;
       time_t generation_time_ = 0;
   };
   ```

2. Create `SessionLog` class:
   ```cpp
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
       
       bool load(const std::string &path);
       bool append(const Event &event);
       const Event* last_event() const;
       bool rollover_midnight(time_t now);
       bool archive(const std::string &date);
       
   private:
       std::string path_;
       std::vector<Event> events_;
       mutable SemaphoreHandle_t mutex_;
   };
   ```

3. Create `Authorizer` class:
   ```cpp
   class Authorizer {
   public:
       enum class Result {
           CheckIn,
           CheckOut,
           AdminOverride,
           Rejected_Unregistered,
           Rejected_Blocked,
           Rejected_Reserved,
           Rejected_Busy,
           Rejected_InvalidState,
       };
       
       Result authorize_card(const std::string &card_id, time_t now,
                            const AccessList &list, SessionLog &log);
       
   private:
       Result handle_idle_state(const std::string &card_id, time_t now,
                                const AccessList &list, SessionLog &log);
       Result handle_occupied_state(const std::string &card_id, time_t now,
                                    const AccessList &list, SessionLog &log);
   };
   ```

4. Port all authorization logic from `json_read.py`:
   - Walk-in vs booked user classification
   - Admin override (checkout previous user + check in admin)
   - 15-minute booking grace period
   - Adjacent booking chains for same user
   - Blocked slot handling
   - Session state normalization

5. Write extensive unit tests (critical logic)

**Deliverables:**
- `AccessList`, `SessionLog`, `Authorizer` classes
- Unit tests covering all authorization scenarios (walk-in, booked, admin, conflicts)
- Integration test: card presentation → authorization → GPIO + UI update

**Dependencies:**
- Phase 2 (time gate)
- Phase 3 (GPIO control)
- Phase 4 (config management)

**Risk:** This is the most complex phase. Budget extra time for edge cases.

---

### Phase 6: SFTP Client (Week 7-8)
**Goal:** Download access lists and upload logs via SFTP

**Python Reference:**
- `sftp.py` lines 1-200 (SftpClient class)
- Features:
  - SSH host key verification (no TOFU)
  - Password or RSA key authentication
  - Download: `deviceID/access_list/deviceID_access_list.json`
  - Upload: `deviceID/logs/YYYY-MM-DD.json`
  - Size-based equality check (skip upload if same size)

**Tasks:**
1. Evaluate SFTP library options:
   - **Option A:** `libssh2` (ported to ESP-IDF, but large)
   - **Option B:** Custom SFTP over libssh (lighter weight)
   - **Option C:** Switch to HTTPS-based file server (requires server changes)

2. Assuming libssh2, create `SftpClient` class:
   ```cpp
   class SftpClient {
   public:
       struct Config {
           std::string host;
           uint16_t port;
           std::string username;
           std::string password;      // If password auth
           std::string private_key;   // If key auth
           std::string known_hosts;   // Path to known_hosts file
           std::string remote_root;
       };
       
       bool initialize(const Config &config);
       bool download(const std::string &remote_path, const std::string &local_path);
       bool upload(const std::string &local_path, const std::string &remote_path);
       bool file_size(const std::string &remote_path, size_t *size);
       
   private:
       Config config_;
       LIBSSH2_SESSION *session_ = nullptr;
       LIBSSH2_SFTP *sftp_ = nullptr;
       int sock_ = -1;
       
       bool connect();
       void disconnect();
       bool verify_host_key();
   };
   ```

3. Implement host key verification (reject unknown keys)
4. Add connection timeout (5 seconds)
5. Implement download with validation:
   - Parse JSON structure
   - Check generation date (reject if >3 days old)
   - Atomic write (temp file + rename)

6. Implement upload with retry logic:
   - Scan last 30 days of archives
   - Skip if remote size == local size
   - Upload remaining files

7. Schedule downloads (half-hour boundary + MAC offset)
8. Schedule uploads (03:00 + MAC offset, retry on failure)

**Deliverables:**
- `SftpClient` class in `sftp_client.cpp`
- Access list download task (FreeRTOS)
- Log upload task (FreeRTOS)
- UI shows download/upload status in banner

**Dependencies:**
- Phase 4 (config management)
- Phase 5 (access list structure)

**Risk:** SFTP library size may exceed flash budget. Have fallback plan (HTTPS).

---

### Phase 7: Web Portal (Week 9-10)
**Goal:** HTTPS configuration portal for admin

**Python Reference:**
- `web_portal.py` lines 1-300 (Flask + TLS server)
- `auth.py` (password hashing, session tokens)
- `ini_writer.py` (atomic config replacement)
- Features:
  - Self-signed TLS certificate generation
  - Admin password creation (setup code on first boot)
  - Settings form validation
  - Atomic config save + restart trigger

**Tasks:**
1. Create `WebPortal` class:
   ```cpp
   class WebPortal {
   public:
       struct Callbacks {
           std::function<std::string()> get_snapshot;  // JSON status
           std::function<bool(const std::string&)> save_config;
           std::function<void()> request_restart;
       };
       
       bool start(uint16_t port, const Callbacks &callbacks);
       void stop();
       
   private:
       httpd_handle_t server_ = nullptr;
       mbedtls_x509_crt cert_;
       mbedtls_pk_context pkey_;
       
       static esp_err_t login_handler(httpd_req_t *req);
       static esp_err_t status_handler(httpd_req_t *req);
       static esp_err_t settings_handler(httpd_req_t *req);
       static esp_err_t save_handler(httpd_req_t *req);
       
       bool load_or_generate_certificate();
       bool verify_session(httpd_req_t *req);
   };
   ```

2. Generate self-signed TLS certificate on first boot (store in NVS)
3. Implement session management (30-minute timeout)
4. Create HTML forms for settings (embedded in firmware as LittleFS)
5. Validate settings server-side before saving
6. Atomic config save (backup old config, write new, delete backup on success)
7. Restart trigger (via FreeRTOS task notification)

**Deliverables:**
- `WebPortal` class in `web_portal.cpp`
- HTML/CSS/JS assets in `data/` directory
- Settings editable via web browser
- Device restarts safely after config save

**Dependencies:**
- Phase 4 (config management)
- Phase 5 (session state for safe restart)

**Risk:** mbedTLS memory usage may require PSRAM allocation (see memory note in DUAL_MODE_SYSTEM_ARCHITECTURE.md).

---

### Phase 8: UI Implementation (Week 11-12)
**Goal:** Card reader UI for square 480x480 display

**Python Reference:**
- `panel_ui_qt.py` lines 1-500 (QtUi class)
- `ui_components.py` (custom widgets)
- `messages.py` (localized strings)
- Screens:
  - Idle state: room name, device name, "Tap card to start"
  - Running state: user name, session end time, next booking
  - Admin override: "Admin override", no end time
  - Walk-in: "Walk-in user", end time (if next booking exists)
  - Overtime: session expired but equipment still ON
  - Startup: NTP sync progress
  - Errors: card invalid/busy/blocked/reserved

**Tasks:**
1. Design square UI layout (480x480 vs original 800x480):
   ```
   ┌────────────────────────────┐
   │     Room Name (top)        │
   │   Device Name (subtitle)   │
   ├────────────────────────────┤
   │                            │
   │   [Large status icon]      │
   │                            │
   │   Current user / status    │
   │   Session end time         │
   │   Next booking time        │
   │                            │
   ├────────────────────────────┤
   │  [Card icon] Tap to start  │  ← Always visible
   ├────────────────────────────┤
   │  [Activity banner]         │  ← Download/upload status
   └────────────────────────────┘
   ```

2. Create `CardReaderUI` class:
   ```cpp
   class CardReaderUI {
   public:
       void initialize(lv_obj_t *root);
       
       void set_device_info(const std::string &room, const std::string &device);
       void set_idle_state();
       void set_running_state(const std::string &user, time_t end_time, time_t next_booking);
       void set_admin_state(time_t next_booking);
       void set_walkin_state(time_t end_time);
       void set_overtime_state();
       
       void show_card_feedback(const std::string &message, bool success);
       void show_startup_progress(int attempt, int total);
       void set_access_list_status(time_t generation_time);
       void set_download_status(bool active);
       void set_upload_status(bool active);
       
   private:
       lv_obj_t *root_ = nullptr;
       lv_obj_t *room_label_ = nullptr;
       lv_obj_t *device_label_ = nullptr;
       lv_obj_t *status_icon_ = nullptr;
       lv_obj_t *user_label_ = nullptr;
       lv_obj_t *end_time_label_ = nullptr;
       lv_obj_t *next_booking_label_ = nullptr;
       lv_obj_t *card_prompt_ = nullptr;
       lv_obj_t *banner_ = nullptr;
       lv_obj_t *message_popup_ = nullptr;
   };
   ```

3. Implement color themes:
   - Idle: neutral (gray/blue)
   - Running: green
   - Admin: amber
   - Overtime: red
   - Error: red flash

4. Add overlay messages (2-second card feedback)
5. Add persistent banner (download/upload in progress)
6. Add startup screen (NTP sync progress)

**Deliverables:**
- `CardReaderUI` class in `card_reader_ui.cpp`
- All states visually distinct
- Responsive to touch (card prompt clickable for debug)
- Localization support (English + Chinese)

**Dependencies:**
- Phase 0 (CrystalUI integration)
- Phase 5 (session states)

---

### Phase 9: Integration & State Machine (Week 13)
**Goal:** Wire all components together in main app

**Python Reference:**
- `__init__.py` lines 1-585 (main program flow)
- State machine:
  - INIT → wait for time sync → RUNNING
  - RUNNING → handle card presentations, refresh GPIO, schedule downloads/uploads

**Tasks:**
1. Implement `CardReaderApp::onCreate()`:
   ```cpp
   bool CardReaderApp::onCreate() {
       // 1. Load configuration
       if (!config_.load()) {
           show_config_error();
           return false;
       }
       
       // 2. Initialize hardware
       hardware_.initialize(config_.interlock_pin(), config_.led_pin(), config_.buzzer_pin());
       hardware_.interlock_off();
       hardware_.led_flash(500, -1);  // Flash during startup
       
       // 3. Initialize UI
       ui_.initialize(root());
       ui_.set_device_info(config_.room_name(), config_.device_name());
       ui_.show_startup_progress(0, 10);
       
       // 4. Start time sync (gate)
       time_gate_.start([this]() { on_time_ready(); });
       
       // 5. Start serial reader (but gate card presentations)
       serial_.start(
           [this](const std::string &id) { on_card_presented(id); },
           [this]() { on_card_error(); }
       );
       
       return true;
   }
   ```

2. Implement time sync callback:
   ```cpp
   void CardReaderApp::on_time_ready() {
       // 1. Load session state from log
       if (!log_.load("/storage/accesslog.json")) {
           log_.create_new();
       }
       log_.rollover_midnight(time(nullptr));
       
       // 2. Restore hardware state
       auto last = log_.last_event();
       if (last && last->type != SessionLog::EventType::CheckOut) {
           hardware_.interlock_on();
       } else {
           hardware_.interlock_off();
       }
       
       // 3. Update UI
       refresh_session_display();
       hardware_.led_on();
       hardware_.tone();
       
       // 4. Start background tasks
       start_download_task();
       start_upload_task();
       start_refresh_task();  // Minute-boundary GPIO refresh
       
       // 5. Start web portal
       if (config_.web_enabled()) {
           web_portal_.start(config_.web_port(), {
               .get_snapshot = [this]() { return get_status_snapshot(); },
               .save_config = [this](auto cfg) { return save_config(cfg); },
               .request_restart = [this]() { request_restart(); }
           });
       }
       
       initialized_ = true;
   }
   ```

3. Implement card presentation handler:
   ```cpp
   void CardReaderApp::on_card_presented(const std::string &card_id) {
       if (!initialized_) {
           ui_.show_card_feedback("Time not synchronized", false);
           return;
       }
       
       // Check duplicate window (10 seconds)
       time_t now = time(nullptr);
       if (now - last_card_time_ < 10 && card_id == last_card_id_) {
           return;
       }
       last_card_time_ = now;
       last_card_id_ = card_id;
       
       // Load access list
       AccessList list;
       if (!list.load("/storage/accesslist.json") || !list.is_valid()) {
           ui_.show_card_feedback("Access list unavailable", false);
           hardware_.error_sequence();
           return;
       }
       
       // Authorize
       auto result = authorizer_.authorize_card(card_id, now, list, log_);
       handle_authorization_result(result, card_id);
   }
   ```

4. Implement authorization result handler:
   ```cpp
   void CardReaderApp::handle_authorization_result(
       Authorizer::Result result, const std::string &card_id) {
       
       switch (result) {
           case Authorizer::Result::CheckIn:
               hardware_.interlock_on();
               hardware_.tone();
               ui_.show_card_feedback("Session started", true);
               break;
               
           case Authorizer::Result::CheckOut:
               hardware_.interlock_off();
               hardware_.tone();
               ui_.show_card_feedback("Session ended", true);
               break;
               
           case Authorizer::Result::AdminOverride:
               hardware_.interlock_on();
               hardware_.tone();
               ui_.show_card_feedback("Admin override", true);
               break;
               
           case Authorizer::Result::Rejected_Unregistered:
               hardware_.error_sequence();
               ui_.show_card_feedback("Card not registered", false);
               break;
               
           // ... other rejection cases
       }
       
       refresh_session_display();
   }
   ```

5. Implement scheduled tasks:
   - Download task: half-hour boundary + MAC offset
   - Upload task: 03:00 + MAC offset
   - Refresh task: every minute (check for midnight rollover, overtime state)

6. Add error recovery:
   - SFTP failure → retry with exponential backoff
   - Log write failure → show persistent error
   - Serial disconnect → attempt reconnect

**Deliverables:**
- Complete `CardReaderApp` class
- All components integrated
- State machine handles all transitions
- Error recovery functional

**Dependencies:**
- All previous phases

---

### Phase 10: Testing & Validation (Week 14-15)
**Goal:** End-to-end testing on hardware

**Test Categories:**

#### 10.1 Unit Tests
- [x] Serial frame parsing (checksum, error frames)
- [x] Authorization logic (all scenarios from Python tests)
- [x] Access list validation (malformed JSON, expired lists)
- [x] Session log rollover (midnight boundary)
- [x] Booking time logic (walk-in, booked, admin)

#### 10.2 Integration Tests
- [ ] Time sync → card presentation → authorization → GPIO
- [ ] Access list download → authorization with new list
- [ ] Log upload → verify remote files
- [ ] Web portal → config save → device restart
- [ ] Overnight operation (midnight rollover, scheduled upload)

#### 10.3 Hardware Tests
- [ ] Serial communication with real ESP32 card reader
- [ ] GPIO outputs (interlock relay, LED, buzzer)
- [ ] Touch screen responsiveness
- [ ] Network reconnection after WiFi dropout
- [ ] NTP sync after power cycle

#### 10.4 Edge Cases
- [ ] Card presentation during download (should queue)
- [ ] Network failure during upload (should retry)
- [ ] Access list 2+ days old (should warn but allow)
- [ ] Admin override when no access list (should reject)
- [ ] Walk-in takeover of no-show booking (after 15 min grace)
- [ ] Adjacent bookings for same user (should chain)
- [ ] Blocked slot during admin session (admin overrides)
- [ ] Overtime state (session end passed, equipment stays ON)

#### 10.5 Performance Tests
- [ ] Memory usage over 24 hours (no leaks)
- [ ] SFTP download/upload speed (target <5 seconds for typical files)
- [ ] UI responsiveness during SFTP operations
- [ ] Boot time (target <10 seconds to ready state)

**Deliverables:**
- Test reports for all categories
- Known issues documented
- Performance benchmarks

**Dependencies:**
- Phase 9 complete
- Hardware available

---

## 4. Memory Budget

### 4.1 Flash Budget

| Component | Estimated Size | Notes |
|-----------|----------------|-------|
| Crystal OS core | 1.2 MB | HAL, shell, LVGL, WiFi, mbedTLS |
| Card reader app code | 300 KB | Authorization logic, UI, state machine |
| SFTP library (libssh2) | 400 KB | May be too large; consider alternatives |
| Web portal assets | 100 KB | HTML/CSS/JS compressed |
| **Total** | **2.0 MB** | Fits in 3 MB partition |

### 4.2 DRAM Budget

| Component | Estimated Size | Notes |
|-----------|----------------|-------|
| Crystal OS baseline | 200 KB | HAL, LVGL, WiFi stack |
| Card reader app | 50 KB | State, buffers |
| SFTP session | 32 KB | SSH buffers (use PSRAM if needed) |
| Web portal | 24 KB | HTTP server + TLS context |
| Stacks (5 tasks × 4 KB) | 20 KB | Serial, SFTP, upload, refresh, HTTP |
| **Total** | **326 KB** | Fits in available DRAM |

### 4.3 PSRAM Usage

| Component | Size | Notes |
|-----------|------|-------|
| LVGL framebuffer | 460 KB | 480×480×16bpp |
| Access list JSON | 32 KB | Parsed in PSRAM |
| Session log | 16 KB | Current day events |
| SFTP buffers | 32 KB | Download/upload buffers |
| **Total** | **540 KB** | Plenty of headroom in 8 MB PSRAM |

---

## 5. Risk Mitigation

### 5.1 High-Risk Items

| Risk | Impact | Mitigation |
|------|--------|------------|
| **SFTP library too large** | Cannot fit in flash | Fallback: HTTPS-based file server (requires server changes) |
| **Authorization logic bugs** | Incorrect access decisions | Extensive unit tests, port Python test suite |
| **Memory fragmentation** | Crashes after hours | Use PSRAM for large buffers, monitor heap over time |
| **Network instability** | Download/upload failures | Exponential backoff, persistent retry, offline operation mode |
| **TLS handshake OOM** | Web portal unavailable | Use PSRAM for mbedTLS buffers (see memory note) |

### 5.2 Medium-Risk Items

| Risk | Impact | Mitigation |
|------|--------|------------|
| **Serial protocol mismatch** | Card IDs corrupted | Strict checksum validation, error logging |
| **Midnight rollover bug** | Log corruption | Test with accelerated time, dry-run mode |
| **UI layout on square screen** | Information crowded | Iterate with mockups, prioritize essentials |
| **NTP sync failure** | Device stuck in startup | Retry loop with user guidance, manual time set fallback |

---

## 6. Testing Strategy

### 6.1 Development Testing
- Unit tests for each class (GoogleTest framework)
- Mock objects for hardware (virtual GPIO, UART, SFTP)
- CI/CD pipeline for automated tests

### 6.2 Hardware Testing
- Dedicated test device with mock card reader
- Python script to send test frames over UART
- Mock SFTP server for download/upload testing
- Lab environment with real equipment relay

### 6.3 Field Testing
- Pilot deployment at one lab (1 month)
- Daily log review for errors
- User feedback collection
- Performance monitoring (memory, uptime)

---

## 7. Deployment Plan

### 7.1 Factory Configuration
1. Flash kiosk mode firmware
2. Boot device in factory mode
3. Connect to temporary WiFi AP hosted by device
4. Access web portal at `https://192.168.4.1`
5. Enter admin setup code (shown on screen)
6. Configure device ID, room name, SFTP credentials
7. Save and restart
8. Device connects to production WiFi
9. First access list download
10. Ready for operation

### 7.2 OTA Updates (Future)
- SFTP-based firmware delivery
- Staged rollout (pilot → full deployment)
- Rollback capability
- Zero-downtime updates (outside operating hours)

---

## 8. Maintenance & Operations

### 8.1 Admin Tasks
- Access list updates (via SFTP server)
- Log retrieval (via SFTP server or web portal)
- Configuration changes (via web portal)
- Firmware updates (via SFTP + web portal trigger)

### 8.2 Monitoring
- Web portal status page shows:
  - Current session state
  - Last access list download time
  - Last log upload time
  - Network status
  - Uptime
  - Memory usage

### 8.3 Troubleshooting
- Settings overlay network diagnostics (ping, DNS)
- Serial console logs (via USB)
- Remote SSH access (future, requires security review)
- Factory reset button (erase NVS, restore defaults)

---

## 9. Timeline Summary

| Phase | Duration | Deliverable |
|-------|----------|-------------|
| 0. Prerequisites | 1 week | Kiosk mode infrastructure |
| 1. Serial | 1 week | Card frame parsing |
| 2. Time gate | 1 week | NTP sync before operation |
| 3. GPIO | 1 week | Interlock, LED, buzzer |
| 4. Config | 1 week | NVS + JSON config |
| 5. Authorization | 2 weeks | Core business logic |
| 6. SFTP | 2 weeks | Download/upload |
| 7. Web portal | 2 weeks | Admin interface |
| 8. UI | 2 weeks | Square display layout |
| 9. Integration | 1 week | State machine |
| 10. Testing | 2 weeks | Validation |
| **Total** | **15 weeks** | Production-ready |

Add 20% buffer for unknowns: **18 weeks (~4.5 months)**

---

## 10. Success Criteria

### 10.1 Functional Requirements
- [x] Device boots in kiosk mode directly into card reader app
- [ ] NTP sync required before accepting cards
- [ ] Serial card reader communicates reliably
- [ ] Authorization logic matches Python reference implementation
- [ ] GPIO interlock controls equipment power
- [ ] SFTP downloads access lists every 30 minutes
- [ ] SFTP uploads logs daily at 03:00
- [ ] Web portal allows admin configuration
- [ ] UI adapts to square 480×480 display
- [ ] Settings overlay provides network diagnostics

### 10.2 Non-Functional Requirements
- [ ] Boot time <10 seconds
- [ ] Card response time <500 ms
- [ ] Memory stable over 24+ hours
- [ ] No crashes during 1-week soak test
- [ ] SFTP operations <5 seconds
- [ ] Web portal usable on mobile browser

### 10.3 Operational Requirements
- [ ] Logs uploaded reliably for 30 days
- [ ] Access list updates propagate within 30 minutes
- [ ] Admin can reconfigure without reflashing
- [ ] Device recovers from network outages
- [ ] Midnight rollover preserves session state

---

## 11. Next Steps

1. **Review this plan** with stakeholders
2. **Approve architecture** (DUAL_MODE_SYSTEM_ARCHITECTURE.md)
3. **Set up development environment** (ESP-IDF, Crystal OS toolchain)
4. **Begin Phase 0** (kiosk mode infrastructure)
5. **Establish weekly checkpoints** (review progress, adjust timeline)

---

**Questions for stakeholders:**
- Is the 18-week timeline acceptable?
- Should we prioritize HTTPS over SFTP to reduce library size?
- Are there additional hardware pins needed (e.g., physical button, status LEDs)?
- What is the factory configuration process (AP mode vs. USB serial)?
- Should we support Chinese localization from day one?

---

**End of Development Plan**
