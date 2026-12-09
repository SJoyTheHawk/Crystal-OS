# Crystal OS Dual-Mode Revised Implementation Plan

**Author:** Crystal OS Team
**Created:** 2025-01-23
**Status:** Active Implementation Plan
**Updated:** 2026-12-10
**Related:** [Deployment contract and earlier evidence](DUAL_MODE_SYSTEM_ARCHITECTURE.md)

## 1. Executive Summary

This document is the **active source of truth** for dual-mode (Personal vs. Kiosk) implementation and the card reader migration project. It maps every requirement from the original guides to implementation status, explicitly distinguishing between:

- **Already implemented** features in the current codebase
- **Requires implementation** using existing Crystal OS APIs
- **Requires redesign** to match actual APIs (guides assumed non-existent interfaces)
- **Deferred** with stated reasons
- **Rejected** with stated reasons

**Sequencing (2026-12-10):** The v0.18.0 dual-mode checkpoint is complete for the tested P4 Clock workflow. Continue outstanding kiosk qualification in parallel with host-only reader protocol work. Keep physical UART integration deferred until the external reader is connected and wiring is confirmed.

**Current Status (2026-12-10):** Fixed-app composition, auto-start, shell/control guards and P4 recovery checks are captured in v0.18.0. User confirms Home-pill/card-switch swipes are disabled and Clock app controls work. Broader hardware qualification and authenticated maintenance remain open. The next reader increment is a host-tested frame parser; UART is not enabled. See [implementation status](IMPLEMENTATION_STATUS.md) for verification.

**Reconciliation:** The planning handoff predates the current source and the dated implementation records at the top of the system architecture/code guides. Those current sections remain useful evidence; their restored original samples are historical. This plan's numbering differs from their earlier seven-phase tracker. Preserve the current restrictive kiosk deployment contract while implementing the migration.

---

## 2. Codebase Audit: What Actually Exists

### 2.1 Implemented Kiosk Mode Features ✅

| Feature | Implementation | Location | Status |
|---------|---------------|----------|--------|
| **Kconfig mode selection** | `CRYSTAL_MODE_PERSONAL` / `CRYSTAL_MODE_KIOSK` choice | `main/Kconfig.projbuild` lines 1-30 | ✅ Complete |
| **Kiosk app ID config** | `CRYSTAL_KIOSK_APP` string | `main/Kconfig.projbuild` line 21-28 | ✅ Complete |
| **Conditional app compilation** | `#if !CONFIG_CRYSTAL_MODE_KIOSK` guards | `main/main.cpp` lines 21-99 | ✅ Complete |
| **Control panel disabled in kiosk** | Control panel start blocked | `components/crystal_shell/src/crystal_shell.cpp` lines 60-78 | ✅ Complete |

### 2.2 Kiosk Runtime Status

| Feature | Original Guide Reference | Actual Status | Priority |
|---------|-------------------------|---------------|----------|
| **Kiosk app auto-start** | Current startup and shell | Implemented; P4 Clock boot recorded, remaining device checks open | 🔴 Critical |
| **Home gesture handling** | Current shell guards | Disabled in kiosk; earlier P4 touch check recorded | 🔴 Critical |
| **Crash recovery/restart** | DUAL_MODE_CODE_GUIDE.md §3.5 | ❌ Not implemented | 🟡 High |
| **Admin authentication** | DUAL_MODE_CODE_GUIDE.md §4.2-4.3 | ❌ Not implemented | 🟢 Medium |
| **Settings panel gating** | Current shell guards | General Settings/Quick Settings blocked; maintenance design pending | 🟢 Medium |
| **Safe mode screen** | DUAL_MODE_CODE_GUIDE.md §3.5 | ❌ Not implemented | 🟢 Medium |

### 2.3 Actual Crystal OS APIs (Not in Guides)

The original guides referenced non-existent classes. Here are the **actual APIs**:

| Guide Reference | Actual API | Notes |
|----------------|------------|-------|
| `CrystalShell` class | `crystal_shell_init()` function + globals | C-style API, not C++ class |
| `CrystalSettings` overlay | Quick Settings panel (top-drag) | Exists but not extensible per guides |
| `crystal_shell::switchToApp()` | Brookesia phone app manager | Managed by `ESP_Brookesia_Phone` |
| `shell.registerAppFactory()` | App factories in `main.cpp` | Manual registration, no shell registry API |
| Launcher app | Brookesia built-in app carousel | Not a separate `LauncherApp` class |
| Settings panels | Fixed Quick Settings implementation | No dynamic panel registration API |

**Key Finding:** The guides assumed a C++ object-oriented shell architecture that doesn't exist. Crystal OS uses `ESP_Brookesia_Phone` (from esp-brookesia component) with C-style hooks, not a `CrystalShell` class.

---

## 3. Phased Implementation Plan

### Phase 1: Kiosk Mode Core (**Highest Priority**)

**Goal:** Make kiosk mode actually boot into the specified app and handle gestures correctly.

#### 1.1 Auto-Start Kiosk App

**Requirement:** Boot directly into `CONFIG_CRYSTAL_KIOSK_APP` without presenting the launcher.

**Current Status:** Implemented. Earlier P4 Clock boot evidence is recorded in [system architecture](DUAL_MODE_SYSTEM_ARCHITECTURE.md). Full S3/P4 device qualification remains open.

**Implementation:**
1. `main/CMakeLists.txt` validates the stable ID and links only its compiled factory.
2. `main/main.cpp` skips writable package restoration and installs that firmware entry.
3. `crystal_shell_init()` requires exactly the configured app in kiosk, then starts slot zero through Brookesia's START event. A failed start returns false to the existing boot failure path.
4. Kiosk selection bypasses reads and writes of the Personal profile's saved card.
5. Brookesia still constructs its shared home internals; startup stays covered by the boot screen/backlight sequencing until the app is ready. Removing those framework internals is not needed for this increment.

**Exit Criteria:**
- [x] Fixed-app startup and explicit failure propagation implemented
- [ ] Build the current Clock image for ESP32-S3 and ESP32-P4
- [x] Earlier ESP32-P4 Clock boot recorded (not a fresh hardware test)
- [ ] Verify current startup on both physical boards
- [ ] Hardware fault test confirms no launcher frame on startup failure

**Dependencies:** None. Crash-loop recovery and a restricted failure screen remain Phase 2 work.

---

#### 1.2 Home Gesture Handling

**Requirement:** Home gesture disabled or repurposed in kiosk mode (no return to launcher).

**Current Status:** Implemented: kiosk Home navigation is ignored in the shell. User confirms Home-pill/card-switch swipes are disabled on the P4 Clock kiosk; Clock app controls work.

**Implementation:** `components/crystal_shell/src/crystal_shell.cpp` ignores Home navigation and leaves app input available. Forwarding Home to app Back would be a separate behavior change.

**Exit Criteria:**
- [x] Kiosk Home guard implemented
- [x] Earlier P4 Home/card-switch/Quick Settings touch check recorded
- [ ] Repeat input qualification on both boards and document the service procedure

**Dependencies:** Phase 1.1.

---

#### 1.3 Back Gesture Handling

**Requirement:** Back gesture always handled by app (no shell intervention).

**Current Status:** The base `CrystalApp::onBack()` consumes system Back in kiosk mode; subclasses can handle their own navigation. The reader lifecycle test checks that Back keeps the app foreground. Physical gesture routing still needs board validation.

**Implementation Plan:**
1. Test current back gesture behavior in kiosk mode
2. If back returns to launcher, add kiosk mode guard
3. Ensure back always calls app's `onBack()` method

**Code Location:** `components/crystal_shell/src/crystal_shell.cpp` or `components/crystal_app/src/crystal_app.cpp`

**Exit Criteria:**
- [ ] In kiosk mode, back gesture calls app's `onBack()`
- [ ] App can implement multi-level navigation (subpages)
- [ ] No return to launcher on unhandled back

**Dependencies:** Phase 1.1

**Estimated Effort:** 1-2 hours

---

### Phase 2: Crash Recovery & Resilience

**Goal:** Kiosk apps restart automatically on crash; device never stuck in error state.

#### 2.1 App Crash Detection & Restart

**Status:** Implemented; device qualification in progress.

`main/crystal_kiosk_recovery.cpp` binds a persistent NVS boot record to the
running firmware ELF SHA-256. Panic/watchdog resets and explicit foreground-loss
restarts consume a retry. Three consecutive failures without a full 60-second
healthy app run hold restricted recovery. The count saturates and ordinary
software reboot cannot clear a held state. A cold/operator reset or different
firmware image starts a new budget. Timestamp is zero until wall time is valid.

This replaces the earlier hypothetical in-process `app->run()` crash handler:
CPU exceptions reset the MCU through ESP-IDF. Graceful app close/pause is covered
before LVGL's next draw, then restarts the MCU after one second. Boot time adds
to recovery latency. The policy counts consecutive unhealthy attempts rather
than assuming SNTP provides a reliable rolling wall-clock window.

**Exit Criteria:**
- [x] Host crash-budget and healthy-run boundary tests
- [x] P4 forced STOP: three retries then held restricted screen
- [x] P4 panic-reset loop: three aborts then restricted recovery (2026-12-10)
- [x] Final normal Clock image runs healthy for 60 seconds and clears the budget
- [ ] S3 device fault/soak and OTA rollback tests

#### 2.2 Restricted Recovery Screen

**Status:** Implemented with user-confirmed P4 failed-start rendering.

A missing/failed target or exhausted retry budget shows an opaque “Application
unavailable / This device needs service” screen. It exposes no Settings,
launcher, install, pairing or restart controls. This follows the current
restricted service contract and replaces the old proposal for public Settings
and Restart buttons. A technician can retry via physical reset or install a
replacement image; authenticated maintenance design remains separate work.

Failed startup does not release background services or OTA confirmation. The
recovery screen replaces the boot overlay while the display lock is held.
General pre-display/core initialization failure handling remains the existing
abort/bootloader behavior and needs separate platform qualification.

**Exit Criteria:**
- [x] P4 real `onCreate()` failure holds screen without repeated resets
- [x] User confirms physical restricted screen has no launcher/Settings controls
- [ ] Missing-app fixture and S3 physical rendering check
- [ ] Full reset/power-loss/OTA qualification

---

### Phase 3: Admin Authentication (**Deferred to v2**)

**Reason for Deferral:** Card reader app (Phase 5) has its own web portal authentication. Generic admin unlock is a nice-to-have but not required for initial kiosk deployment. Can be added later if other kiosk apps need it.

**Original Requirements:**
- PIN entry screen on device
- Web token unlock via portal
- Inactivity timeout
- Unlocks "advanced" settings panels

**Decision:** Defer until multiple kiosk apps exist that need this feature.

**Alternative:** Each kiosk app implements its own admin portal (like card reader does).

---

### Phase 4: Settings Integration (Partial Implementation)

**Goal:** Preserve the current kiosk Settings restrictions and define controlled service access.

#### 4.1 Settings Panel Availability

**Current contract:** General Quick Settings and Settings entry points are blocked in kiosk mode. The earlier proposal to expose WiFi/general Settings conflicts with the current deployment contract and must not be implemented implicitly.

**Status:** Initial entry-point guards exist. Earlier P4 touchscreen validation is recorded; physical buttons, USB and remaining qualification checks stay open.

**Exit Criteria:**
- [ ] Verify all public entry paths remain blocked on both boards
- [ ] Define and approve authenticated maintenance/provisioning access before exposing configuration
- [ ] Verify Personal mode keeps its existing Settings behavior

---

#### 4.2 Panel Content Restrictions

**Status:** The whole general Settings surface is currently blocked in kiosk mode. Granular panel selection is deferred until the maintenance/provisioning model is defined. Do not reopen Manage Apps, Developer Tools, pairing or local management from this migration.

**Dependency:** Maintenance design and service/update security requirements in the deployment contract.

---

### Phase 5: Card Reader Migration (**Host-only protocol work may proceed; hardware integration gated**)

**Goal:** Port HKU ITS Smartcard Reader from Python/Raspberry Pi to native C++/Crystal OS.

This is a **complete application**, not just a kiosk mode feature. It runs in kiosk mode but is developed as a standalone workstream.

---

#### 5.1 Card Reader Project Structure

**Status:** Lifecycle skeleton implemented; compilation/lifecycle checks and physical boot verification tracked in [implementation status](IMPLEMENTATION_STATUS.md).

**Implementation:**
- `components/crystal_card_reader/CMakeLists.txt`, `include/card_reader_app.hpp`, and `src/card_reader_app.cpp` provide `CardReaderApp : CrystalApp`.
- `main/CMakeLists.txt` permits `card_reader` on S3/P4, links only this app in the selected kiosk build and defines `CRYSTAL_KIOSK_APP_CARD_READER`.
- `main/main.cpp` registers the stable `card_reader` ID through `CrystalAppEntry`.
- `onCreate()`/`onDestroy()` log lifecycle events; the initial app screen is blank. The existing base-class kiosk Back guard keeps it foreground.
- UART, GPIO, authorization, transfer and portal services are added in their own phases. Define those class interfaces alongside their implementations rather than copying speculative APIs from the old guide.

**Exit Criteria:**
- [x] Component, compiled factory and stable registry ID added
- [x] `CRYSTAL_KIOSK_APP` string accepts `card_reader` (the existing Kconfig is not a dropdown)
- [x] Host Brookesia lifecycle check passes (install/start/Back/stop/restart/teardown)
- [x] ESP32-S3 and ESP32-P4 isolated card reader kiosk builds pass (2026-12-10)
- [ ] Flash each board and verify blank foreground app plus `Card Reader onCreate` log

**Dependencies:** Phase 1.1. No protocol or GPIO decision is needed for this skeleton.

---

#### 5.2 Serial Communication (UART Card Reader)

**Requirement:** Parse newline-terminated card frames, then read them from the ESP32 card reader module via UART (115200 baud).

**Protocol:** `c=<card_id><checksum_hex>\n`

**Python Reference:** `rc522_sn.py` lines 1-114

**Status:** Parser is the next increment and will be host-tested without UART. UART transport remains deferred until reader hardware and wiring are available.

**Implementation:**
1. Implement a bounded host-testable parser for prefix, card ID, XOR checksum and newline framing.
2. Apply the source protocol's 10-second suppression of a repeated most-recent accepted ID.
3. Add the ESP-IDF UART adapter only after the external reader is connected and wiring is confirmed.

**Code Location:** `components/crystal_card_reader/src/card_frame_parser.cpp`; add the UART adapter separately when hardware is available.

**Exit Criteria:**
- [ ] Host parser accepts valid frame `c=1234567856\n` (XOR checksum is `56`)
- [ ] Class parses card ID "12345678" correctly
- [ ] Invalid checksum rejected
- [ ] Duplicate within 10s suppressed
- [ ] Unit tests pass
- [ ] UART receive path verified on connected reader hardware (deferred)

**Dependencies:** Phase 5.1. The parser can be implemented before UART wiring is available.

**Estimated Effort:** 6-8 hours (including tests)

---

#### 5.3 Time Synchronization Gate

**Requirement:** No card accepted until NTP sync succeeds (gate for all operations).

**Python Reference:** `utilities.py` lines 1-50, `__init__.py` lines 223-234

**Status:** ❌ Not implemented

**Implementation:**
1. Use Crystal HAL's existing NTP service: `crystal_hal::syncTime()` or similar
2. Create `TimeGate` class with retry logic (10 attempts, 30s intervals)
3. Display startup progress on UI
4. Gate card presentations until `time_gate_.is_synchronized()`

**Code Location:** `components/crystal_card_reader/src/time_gate.cpp`

**Exit Criteria:**
- [ ] Device boots, shows "Syncing time (1/10)" on display
- [ ] After NTP success, shows "Ready"
- [ ] Card presented before sync shows "Time not synchronized"
- [ ] Card accepted after sync

**Dependencies:** Phase 5.1, Crystal HAL NTP integration

**Estimated Effort:** 4-6 hours

**Open Question:** Does Crystal HAL expose NTP API? **Need to verify.**

---

#### 5.4 GPIO Hardware Control

**Requirement:** Control interlock relay (active-low), LED, buzzer.

**Python Reference:** `gpio.py` lines 1-120

**Status:** ❌ Not implemented

**Implementation:**
1. Create `HardwareControl` class
2. Use ESP-IDF GPIO driver
3. Implement:
   - Interlock: `interlockOn()` = GPIO LOW, `interlockOff()` = GPIO HIGH
   - LED: solid on, flash pattern (FreeRTOS task)
   - Buzzer: success tone (200ms), error sequence (3× 100ms beeps)

**Code Location:** `components/crystal_card_reader/src/hardware_control.cpp`

**Exit Criteria:**
- [ ] Interlock relay clicks on/off (measure with multimeter)
- [ ] LED flashes during startup
- [ ] LED solid on when ready
- [ ] Success beep plays (200ms tone)
- [ ] Error pattern plays (3× 100ms beeps)

**Dependencies:** Phase 5.1

**Estimated Effort:** 4-6 hours

---

#### 5.5 Configuration Management

**Requirement:** Store device config in NVS (device ID, room name, SFTP credentials, GPIO pins, etc.)

**Python Reference:** `loadinifile.py`, `default_param.py`

**Status:** ❌ Not implemented

**Implementation:**
1. Create `ConfigManager` class with JSON schema
2. Store config in NVS as JSON blob
3. Provide factory defaults
4. Validate required fields (device ID, SFTP host, etc.)

**Code Location:** `components/crystal_card_reader/src/config_manager.cpp`

**Exit Criteria:**
- [ ] First boot loads factory defaults
- [ ] Config saved to NVS persists across reboots
- [ ] Invalid config (missing device ID) rejected with error message
- [ ] Web portal (Phase 5.9) can edit and save config

**Dependencies:** Phase 5.1

**Estimated Effort:** 6-8 hours

---

#### 5.6 Access List & Authorization Logic

**Requirement:** Port Python authorization rules exactly (walk-in, booked, admin override, grace periods).

**Python Reference:** `json_read.py` lines 1-650 (entire file)

**Status:** ❌ Not implemented

**This is the most complex phase.** Authorization logic has many edge cases:
- Walk-in vs. booked user classification
- 15-minute booking grace period
- Admin override (kick current user, check in admin)
- Adjacent booking chains (extend session)
- Blocked time slots
- Session state normalization

**Implementation:**
1. Create `AccessList` class (parse JSON, find user, find booking)
2. Create `SessionLog` class (read/write log file, rollover midnight)
3. Create `Authorizer` class (authorization decision tree)
4. **Port logic line-by-line from Python** (do not simplify)

**Code Location:**
- `components/crystal_card_reader/src/access_list.cpp`
- `components/crystal_card_reader/src/session_log.cpp`
- `components/crystal_card_reader/src/authorizer.cpp`

**Exit Criteria:**
- [ ] Unit tests cover all scenarios (walk-in, booked, admin, conflicts)
- [ ] Python test suite ported and passes
- [ ] Integration test: card → authorization → GPIO + UI update
- [ ] Code review confirms logic equivalence with Python

**Dependencies:** Phase 5.4 (GPIO), Phase 5.5 (config)

**Estimated Effort:** 20-30 hours (this is the bulk of the work)

**Risk:** High complexity, many edge cases. Budget extra time for bugs.

---

#### 5.7 SFTP Client

**Requirement:** Download access lists and upload logs via SFTP.

**Python Reference:** `sftp.py` lines 1-200

**Features:**
- SSH host key verification (no TOFU)
- Password or RSA key authentication
- Download: `{device_id}/access_list/{device_id}_access_list.json`
- Upload: `{device_id}/logs/YYYY-MM-DD.json`
- Size-based equality check (skip upload if same size)

**Status:** ❌ Not implemented

**Implementation:**
1. **Library choice:** Evaluate options:
   - **libssh2** (ported to ESP-IDF, but large ~400 KB)
   - **Custom SFTP over libssh** (lighter weight)
   - **HTTPS fallback** (requires server changes)
2. Create `SftpClient` class
3. Implement host key verification
4. Implement download with validation (parse JSON, check date)
5. Implement upload with 30-day archive scan

**Code Location:** `components/crystal_card_reader/src/sftp_client.cpp`

**Exit Criteria:**
- [ ] Download access list from test SFTP server
- [ ] Host key mismatch rejected
- [ ] Wrong password rejected
- [ ] Upload log files successfully
- [ ] Size-based skip works (don't re-upload same file)

**Dependencies:** Phase 5.5 (config), Phase 5.6 (access list structure)

**Estimated Effort:** 15-20 hours

**Risk:** SFTP library size may exceed flash budget. Have fallback plan (HTTPS).

**Open Questions:**
- **SFTP vs. HTTPS:** Should we switch to HTTPS to save flash? **Decision needed from operations team.**
- **Server compatibility:** Can HKU SFTP server be tested before implementation? **Need server details.**

---

#### 5.8 UI Implementation (Square 480×480 Display)

**Requirement:** Card reader UI for square display (not rectangular 800×480 like Raspberry Pi).

**Python Reference:** `panel_ui_qt.py` lines 1-500

**Screens:**
- Idle: "Tap card to start"
- Running: session end time, next booking
- Admin override: no end time
- Walk-in: end time if next booking exists
- Overtime: session expired but equipment ON
- Errors: card invalid/busy/blocked/reserved

**Status:** ❌ Not implemented

**Implementation:**
1. Create `CardReaderUI` class with LVGL
2. Design square layout (see CARD_READER_DESIGN_GUIDE.md §4.1)
3. Implement state-specific screens
4. Add color themes (idle/running/admin/overtime/error)
5. Add overlay messages (card feedback)

**Code Location:** `components/crystal_card_reader/src/card_reader_ui.cpp`

**Exit Criteria:**
- [ ] All states visually distinct
- [ ] Readable on 480×480 display
- [ ] Localization support (English + Chinese)
- [ ] Touch-responsive (Settings button works)

**Dependencies:** Phase 5.6 (session states)

**Estimated Effort:** 12-15 hours

---

#### 5.9 Web Portal (Admin Configuration)

**Requirement:** HTTPS portal for admin to configure device (device ID, SFTP credentials, GPIO pins, etc.)

**Python Reference:** `web_portal.py` lines 1-300

**Features:**
- Self-signed TLS certificate generation
- Admin password authentication
- Settings form with validation
- Atomic config save + device restart

**Status:** ❌ Not implemented

**Implementation:**
1. Create `WebPortal` class using `esp_http_server`
2. Generate self-signed TLS cert on first boot (store in NVS)
3. Implement session management (30-minute timeout)
4. Create HTML forms for settings (embedded as strings)
5. Validate settings server-side before saving
6. Atomic config save (backup old, write new, delete backup)

**Code Location:** `components/crystal_card_reader/src/web_portal.cpp`

**Exit Criteria:**
- [ ] Open `https://[device-ip]:443` in browser
- [ ] Login with password
- [ ] Edit settings and save
- [ ] Device restarts with new config
- [ ] Self-signed cert warning acceptable (local network)

**Dependencies:** Phase 5.5 (config manager)

**Estimated Effort:** 15-20 hours

**Risk:** mbedTLS memory usage may require PSRAM allocation.

---

#### 5.10 Integration & State Machine

**Goal:** Wire all card reader components together in main app.

**Status:** ❌ Not implemented

**Implementation:**
1. Create `CardReaderApp` class inheriting from `CrystalApp`
2. Implement `onCreate()` to initialize all components
3. Implement `onTimeReady()` callback (NTP sync complete)
4. Implement `onCardPresented()` callback (serial card event)
5. Implement `handleAuthorizationResult()` (update GPIO + UI)
6. Start background tasks (download every 30 min, upload at 03:00)

**Code Location:** `components/crystal_card_reader/src/card_reader_app.cpp`

**Exit Criteria:**
- [ ] Device boots to card reader UI
- [ ] Card presentation triggers authorization
- [ ] GPIO interlock responds correctly
- [ ] UI updates with session info
- [ ] Access list downloads in background
- [ ] Logs upload at 03:00

**Dependencies:** All previous card reader phases

**Estimated Effort:** 10-15 hours

---

#### 5.11 Testing & Validation

**Goal:** End-to-end testing on hardware.

**Status:** ❌ Not started

**Test Categories:**
1. **Unit tests:** Authorization logic, access list parsing, session log
2. **Integration tests:** Time sync → card → auth → GPIO
3. **Hardware tests:** Serial, GPIO, network
4. **Edge cases:** Midnight rollover, admin override, walk-in takeover
5. **Performance:** 24-hour soak test, memory leak check

**Exit Criteria:**
- [ ] All unit tests pass
- [ ] All authorization scenarios tested (walk-in, booked, admin, conflicts)
- [ ] Hardware verified (serial, GPIO, SFTP)
- [ ] 24-hour soak test without crashes
- [ ] No memory leaks detected

**Dependencies:** Phase 5.10

**Estimated Effort:** 15-20 hours

---

### Card Reader Timeline Summary

| Phase | Description | Effort (hours) | Dependencies | Priority |
|-------|-------------|----------------|--------------|----------|
| 5.1 | Project structure | 2-3 | Phase 1.1 | 🔴 Critical |
| 5.2 | Serial communication | 6-8 | 5.1 | 🔴 Critical |
| 5.3 | Time gate | 4-6 | 5.1 | 🔴 Critical |
| 5.4 | GPIO control | 4-6 | 5.1 | 🔴 Critical |
| 5.5 | Config management | 6-8 | 5.1 | 🔴 Critical |
| 5.6 | Authorization logic | 20-30 | 5.4, 5.5 | 🔴 Critical |
| 5.7 | SFTP client | 15-20 | 5.5, 5.6 | 🟡 High |
| 5.8 | UI | 12-15 | 5.6 | 🟡 High |
| 5.9 | Web portal | 15-20 | 5.5 | 🟡 High |
| 5.10 | Integration | 10-15 | All above | 🟡 High |
| 5.11 | Testing | 15-20 | 5.10 | 🟡 High |
| **Total** | | **110-151 hours** | | |

**Estimated Calendar Time:** 3-4 months (1 developer, allowing for unknowns)

---

## 4. Open Questions & Decisions Required

### 4.1 Kiosk Mode Behavior

| Question | Options | Recommendation | Decision Needed By |
|----------|---------|----------------|-------------------|
| **Home gesture in kiosk mode** | Current implementation disables Home | Keep current guard; any change needs a decision | Product Owner |
| **Settings panels in kiosk** | General Settings currently blocked | Define authenticated maintenance before exposing panels | Product Owner |
| **Admin authentication** | Implement now or defer? | **Defer to v2** | Product Owner |

### 4.2 Card Reader Decisions

| Question | Options | Recommendation | Decision Needed By |
|----------|---------|----------------|-------------------|
| **SFTP library** | A) libssh2 (~400 KB)<br>B) Custom SFTP<br>C) Switch to HTTPS | **A** (libssh2) if flash allows, else **C** | Ops Team + Developer |
| **Server protocol** | Keep SFTP or switch to HTTPS? | **Keep SFTP** (don't change server) | HKU Operations Team |
| **SFTP server details** | Test server available? | **Need credentials** for testing | HKU Operations Team |
| **Display size** | 480×480 confirmed? | **Yes** (from hardware specs) | Hardware Team |
| **GPIO pins** | Interlock, LED, buzzer pins? | **Configurable** via web portal | Hardware Team |
| **Localization** | English only or + Chinese? | **Both** (from Python original) | Product Owner |

### 4.3 Timeline Decisions

| Question | Options | Recommendation | Decision Needed By |
|----------|---------|----------------|-------------------|
| **Phased delivery** | Deliver kiosk mode first, then card reader? | **Yes** (phases 1-4, then phase 5) | Project Manager |
| **Prototype milestone** | Card reader prototype for demo? | **Phase 5.1-5.6** (no SFTP/Web yet) | Project Manager |
| **Production readiness** | When to deploy to real labs? | **After Phase 5.11** (full testing) | Project Manager |

---

## 5. Rejected Requirements

### 5.1 Hypothetical CrystalShell Class

**Original Guide:** DUAL_MODE_CODE_GUIDE.md referenced `CrystalShell` as a C++ class with methods like `bootKioskMode()`, `switchToApp()`, etc.

**Rejection Reason:** This class does not exist. Crystal OS uses `ESP_Brookesia_Phone` (from esp-brookesia component) with C-style hooks. Rewriting the entire shell architecture to match the guide is out of scope.

**Alternative:** Implement kiosk features using **existing Brookesia APIs and C hooks**, not by creating a new shell class.

---

### 5.2 Dynamic Settings Panel Registration

**Original Guide:** DUAL_MODE_CODE_GUIDE.md §4.1 showed `addPanel("WiFi", createWiFiPanel)` as a dynamic registration API.

**Rejection Reason:** Quick Settings panels are **hardcoded in crystal_shell.cpp**, not dynamically registered. No panel registration API exists.

**Alternative:** Use `#if !CONFIG_CRYSTAL_MODE_KIOSK` guards to conditionally compile panels (Phase 4.2).

---

### 5.3 Admin PIN Entry UI as Reusable Component

**Original Guide:** DUAL_MODE_CODE_GUIDE.md §4.3 showed elaborate PIN entry screen as a generic admin auth component.

**Rejection Reason:** This is **card reader-specific**, not a general OS feature. Card reader app will implement its own web portal authentication (Phase 5.9).

**Alternative:** Defer generic admin auth to v2. Each kiosk app implements its own authentication if needed.

---

## 6. Implementation Priorities

### 6.1 Must-Have for Kiosk Mode v1 (Production)

- ✅ Kconfig mode selection (already done)
- 🔴 Phase 1.1: Auto-start kiosk app
- 🔴 Phase 1.2: Home gesture handling
- 🔴 Phase 1.3: Back gesture handling
- 🟡 Phase 2.1: Crash recovery
- 🟡 Phase 2.2: Safe mode screen
- 🟢 Phase 4.1: Settings availability verification

**Estimated Effort:** 15-20 hours (Phases 1-2, 4.1)

**Timeline:** 1-2 weeks (1 developer)

---

### 6.2 Must-Have for Card Reader v1 (Production)

- 🔴 All of Phase 5 (card reader migration)
- Exceptions: Web portal (Phase 5.9) can be deferred if manual config is acceptable

**Estimated Effort:** 110-151 hours (all card reader phases)

**Timeline:** 3-4 months (1 developer)

---

### 6.3 Nice-to-Have (v2 or Later)

- Phase 3: Generic admin authentication (deferred)
- Phase 4.2: Dynamic settings panel gating (can hardcode for now)
- Phase 5.9: Web portal (if manual config acceptable initially)

---

## 7. Exit Criteria & Verification

### 7.1 Kiosk Mode Ready for Production

- [ ] Device boots directly to specified kiosk app (no launcher)
- [ ] Home gesture does not return to launcher
- [ ] App crashes trigger automatic restart (up to 3 times)
- [ ] Safe mode screen appears after repeated crashes
- [ ] Quick Settings accessible with appropriate panels
- [ ] Builds and flashes successfully on ESP32-S3 and ESP32-P4
- [ ] No regressions in personal mode (launcher still works)

---

### 7.2 Card Reader Ready for Production

- [ ] All Phase 5 tasks complete (5.1-5.11)
- [ ] Unit tests pass (authorization, parsing, logging)
- [ ] Integration tests pass (end-to-end card flow)
- [ ] Hardware verified (serial, GPIO, SFTP, display)
- [ ] 24-hour soak test without crashes or memory leaks
- [ ] Pilot deployment at one lab successful (1 month)
- [ ] Operations team trained on web portal
- [ ] Documentation complete (operator manual, troubleshooting guide)

---

## 8. Historical References

The following documents are **historical references** (not active plans):

- `DUAL_MODE_SYSTEM_ARCHITECTURE.md` — Current deployment contract and earlier evidence; restored original section uses hypothetical APIs
- `DUAL_MODE_CODE_GUIDE.md` — Current source map; restored original examples are historical
- `DUAL_MODE_DESIGN_GUIDE.md` — Design principles (still valid)
- `CARD_READER_DEVELOPMENT_PLAN.md` — Original 15-week plan (still valid, but revised timeline)
- `CARD_READER_CODE_GUIDE.md` — Implementation patterns (still valid)
- `CARD_READER_DESIGN_GUIDE.md` — UI/UX design (still valid)

**Use these guides for:**
- Design principles
- UI mockups
- Authorization logic reference (Python equivalence)
- Testing strategies

**Do not use these guides for:**
- API names (use actual Crystal OS APIs)
- Class structures (use actual component architecture)
- Implementation timeline (use this revised plan)

---

## 9. Next Steps

**Current sequence:** Commit the v0.18.0 P4 dual-mode checkpoint, then start
host-only Phase 5.2 parser work while the remaining kiosk qualification stays
open. UART hardware remains gated on reader availability and confirmed wiring.

### Immediate Actions (This Week)

1. **Decision checkpoint:** Product owner reviews open questions (§4) and provides answers
2. **Startup verification:** Verify the current fixed-app image and failure path on both boards
3. **Input qualification:** Finish physical button/USB and Personal regression checks
4. **Card reader:** Add and host-test the serial frame parser; leave UART disabled

### Short-Term (Next 2 Weeks)

1. Complete Phases 1-2 (kiosk core + crash recovery)
2. Verify Phase 4.1 (public Settings entry points stay blocked)
3. Continue dual-mode hardware/service qualification alongside the parser work

### Medium-Term (Next 2 Months)

1. Complete Phase 5.2-5.6 (card reader core logic)
2. Prototype milestone: card reader accepts cards, authorizes, controls GPIO
3. Demo to stakeholders

### Long-Term (3-4 Months)

1. Complete Phase 5.7-5.11 (SFTP, UI, web portal, integration, testing)
2. Pilot deployment at one lab
3. Production rollout

---

## 10. Status Tracking

| Phase | Status | Started | Completed | Blockers |
|-------|--------|---------|-----------|----------|
| **Kiosk Mode** |
| 1.1 Auto-start | Implemented; hardware qualification open | Existing; hardened 2026-12-10 | | S3/P4 current boot and failure checks |
| 1.2 Home gesture | Guard implemented; earlier P4 touch check | Existing | | Remaining board/input qualification |
| 1.3 Back gesture | Base guard implemented | Existing | | Physical input validation |
| 2.1 Crash recovery | Implemented; P4 fault checks in progress | 2026-12-10 | | S3 hardware, power-loss and OTA checks |
| 2.2 Safe mode | Restricted service screen implemented; P4 user-confirmed | 2026-12-10 | | Remaining target/reset/OTA qualification |
| 4.1 Settings verify | Entry points blocked | Existing | | Remaining board/input qualification |
| 4.2 Panel gating | General Settings blocked; granular service UI deferred | Existing | | Authenticated maintenance design |
| **Card Reader** |
| 5.1 Structure | Skeleton implemented; host-only parser next | 2026-12-10 | | See implementation status for verification |
| 5.2 Serial parser | Next: host-only parser; UART hardware deferred | 2026-12-10 | | External reader/wiring needed for UART adapter |
| 5.3 Time gate | ❌ Not started | | | Crystal HAL NTP API |
| 5.4 GPIO | ❌ Not started | | | Hardware pin assignments |
| 5.5 Config | ❌ Not started | | | |
| 5.6 Authorization | ❌ Not started | | | |
| 5.7 SFTP | ❌ Not started | | | SFTP server details |
| 5.8 UI | ❌ Not started | | | |
| 5.9 Web portal | ❌ Not started | | | |
| 5.10 Integration | ❌ Not started | | | |
| 5.11 Testing | ❌ Not started | | | Hardware availability |

---

## 11. Summary

**This revised plan is now the active source of truth.** It:

1. **Audits the actual codebase:** Fixed-app startup and initial navigation guards exist; recovery and qualification remain open
2. **Maps every requirement:** Explicit status for each feature (implemented/missing/deferred/rejected)
3. **Uses actual APIs:** References real Crystal OS components, not hypothetical classes
4. **Includes card reader:** Full migration plan with all Python features preserved
5. **Tracks decisions:** Open questions documented, waiting for answers
6. **Sets priorities:** Must-have vs. nice-to-have clearly marked
7. **Defines exit criteria:** Measurable completion checks for each phase

**Key Findings:**
- Kiosk auto-start, navigation guards and restricted recovery exist; full dual-mode qualification remains open
- Original guides assumed wrong architecture (CrystalShell class doesn't exist)
- Card reader is a **110-151 hour effort** (3-4 months, 1 developer)
- Several decisions needed from product owner and operations team

**Next milestone:** Commit the v0.18.0 P4 kiosk checkpoint, then implement and host-test Phase 5.2's frame parser while remaining kiosk qualification continues. Keep UART hardware deferred until the reader is connected and wiring is confirmed.

---

**End of Revised Plan**
