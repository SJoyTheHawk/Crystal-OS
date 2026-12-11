# Crystal OS Dual-Mode Code Guide

> **2026-12-10 device update:** P4 real failed startup, three STOP retries, three panic retries and final Clock healthy-minute checks pass. The user confirmed the restricted service screen and that Home-pill/card-switch swipes are disabled while Clock app controls work. [Evidence](../test-evidence/dual-mode/2026-12-10-p4-recovery.txt). Phase 4/7 qualification remains open for physical board buttons, Personal hardware, USB, S3, service and OTA checks.

> **Active work queue:** [Revised implementation plan](DUAL_MODE_REVISED_PLAN.md) and [status](IMPLEMENTATION_STATUS.md). This document preserves the deployment contract and earlier implementation evidence; its phase numbers differ from the revised plan.

**Status:** Phased implementation map
**Reviewed:** 2026-12-10
**Current work:** v0.18.0 captures P4 fixed-app boot, recovery and touch checks; remaining physical board-button, Personal hardware, USB, S3, service and OTA qualification is open

The active statuses and exit criteria are in [DUAL_MODE_REVISED_PLAN.md](DUAL_MODE_REVISED_PLAN.md); earlier phase evidence remains in [DUAL_MODE_SYSTEM_ARCHITECTURE.md](DUAL_MODE_SYSTEM_ARCHITECTURE.md). The [requirements reconciliation ledger](DUAL_MODE_REQUIREMENTS_RECONCILIATION.md) explains where material from the full restored guides is retained, redesigned, deferred, or implemented. The prior version contained code samples for nonexistent classes and components; keep those samples historical and use the paths below as the current integration map.

## Current code boundaries

| Responsibility | Current code | Dual-mode impact |
|---|---|---|
| Firmware composition and app factories | `main/CMakeLists.txt`, `main/main.cpp` | Phase 2 profile selection and Phase 3 selected-app-only composition are implemented |
| App catalog, persisted enable/order state, packages | `components/crystal_registry`, `components/crystal_package` | Phase 3 kiosk install bypasses package catalog and persisted Personal ordering |
| Phone startup and app lifecycle | `main/main.cpp`, ESP-Brookesia phone manager | Phase 3 starts the selected fixed app; P4 boot/failed startup and bounded stop/panic retries verified; remaining qualification open |
| Gestures, app switching, Settings and system pages | `components/crystal_shell` | Home/app-switch and Personal Settings remain blocked; Phase 4a adds public brightness/volume and PIN-gated kiosk settings; hardware checks remain |
| LAN pairing/API and USB developer package install | `components/crystal_control`, calls in `main/main.cpp` | Phase 4 blocks LAN enable and does not start the USB installer in kiosk; negative tests remain |
| Package trust | `components/crystal_signature`, `components/crystal_package` | Phase 5 must define production key ownership and update trust |
| Boot and OTA rollback | `main/crystal_crash.c`, `main/crystal_update.c` | Kiosk recovery uses `main/crystal_kiosk_recovery.cpp`; S3, power loss and OTA qualification remain open |

The current implementation now has a project deployment Kconfig choice, but there is no `CrystalShell` class or `crystal_settings` component. The `card_reader` factory now selects the reader lifecycle skeleton. The actual shell API is the C function `crystal_shell_init(ESP_Brookesia_Phone *)`. The registry includes writable package state, so it cannot decide kiosk authority; kiosk startup bypasses package synchronization and accepts only one firmware-owned entry.

## Historical code audit

The restored reference uses a different phase numbering from the current plan. Its “Phase 1: Kconfig Setup” checklist is configuration work; the old system architecture calls kiosk shell behavior “Phase 1.” In the current plan, Phase 1 means baseline and deployment contract, and deliberately has no firmware changes. Do not treat these phase labels as interchangeable.

At the `v0.17.0` release immediately before dual-mode implementation, the firmware had no `CRYSTAL_MODE_PERSONAL`, `CRYSTAL_MODE_KIOSK`, `CRYSTAL_KIOSK_APP`, or `bootKioskMode()` symbols, and no project-level `main/Kconfig.projbuild`. The old code guide's Phase 1 checklist and its shell/settings/authentication examples were therefore proposals, not implemented firmware. The old `CrystalShell`, `crystal_settings`, and `card_reader` references also do not match this repository's API and app catalog.

The later commit `573948a` both added the initial dual-mode implementation and replaced the guides. Its firmware changes introduced the actual Kconfig profile and build selection; the related current Phase 2 status records build checks. So the answer is: **no, those old Phase 1 examples had not been implemented before the deletion; initial parts of the configuration plan were implemented in the same commit that deleted/replaced the old guide text.** Kiosk startup and shell/control guards were also added in that commit, but are separate later phases in the current plan.

## Phase 1 — Baseline and deployment contract

**Status: Complete (2026-12-10).** This phase changed the architecture documents only.

Checks completed:

- [x] Compared the three guides with `main/main.cpp` and `main/CMakeLists.txt`.
- [x] Verified built-in app IDs and absence of a `card_reader` app at the baseline; the migration skeleton was added 2026-12-10.
- [x] Verified the registry restores package/app state and the shell owns settings and navigation.
- [x] Identified local management and USB package install entry points that require a kiosk policy.
- [x] Replaced sample PIN/web unlock designs with a requirement for a separately threat-modeled service process.
- [x] Defined a phase sequence and measurable exit gates in the system architecture.

No firmware mode setting or kiosk behavior was added in this phase.

## Phase 2 — Build profiles

Add build-time mode configuration while preserving the current default Personal build. Keep Personal and Kiosk configurations in separate build directories so a stale `sdkconfig` cannot silently carry a mode selection across builds.

Implementation checks:

- [x] Define mutually exclusive Personal/Kiosk profiles, defaulting to Personal.
- [x] Validate kiosk app IDs against compiled factories; reject unsupported IDs.
- [x] Create reproducible Personal and Kiosk configuration/build commands.
- [x] Keep the existing default build and artifact Personal unless explicitly selected otherwise.
- [x] Configure/build both profiles cleanly for the current supported targets.
- [x] Record config identity beside each image in `deployment.json` and in the startup log.

**Gate:** both profile builds pass, invalid kiosk IDs fail early, and the default build is still Personal. This phase adds configuration only; it must not advertise kiosk lockdown before the later phases implement it. The profile should therefore carry an explicit development/experimental warning until the full kiosk gates pass.

Build commands (run after activating the intended ESP-IDF environment):

```sh
tools/build_profile.py --target esp32p4 --mode personal
tools/build_profile.py --target esp32p4 --mode kiosk --app clock
tools/build_profile.py --target esp32s3 --mode kiosk --app weather
```

Each command writes to a separate `build/profiles/<target>-<mode>[-<app>]` directory. Supply a different `--build-dir` when preserving an existing profile.

**Status: Complete for the current ESP32-S3 and ESP32-P4 build targets (2026-12-10).** `main/Kconfig.projbuild` adds the Personal/Kiosk choice and `CRYSTAL_KIOSK_APP`; `main/CMakeLists.txt` validates the ID against target-compiled factories and labels Kiosk experimental. `sdkconfig.defaults` retains Personal mode. `tools/build_profile.py` creates a dedicated build directory per target/profile and writes unsigned `deployment.json` metadata beside `crystal_os.bin`, including image SHA-256, mode, target, selected app, source revision, and dirty-tree state. The boot log reports the selected mode. An existing P4-only helper dependency was made target-conditional so the S3 profile configures. The profile helper itself was run against the P4 Personal build and completed successfully.

Verification evidence:

- [x] P4 Personal configure/build passed; artifact: `/private/tmp/crystal-dual-personal/crystal_os.bin`.
- [x] P4 Kiosk configure/build passed; artifact: `/private/tmp/crystal-dual-kiosk/crystal_os.bin`.
- [x] S3 Personal configure/build passed; artifact: `/private/tmp/crystal-dual-s3-personal/crystal_os.bin`.
- [x] S3 Kiosk configure/build passed; artifact: `/private/tmp/crystal-dual-s3-kiosk/crystal_os.bin`.
- [x] P4 Kiosk with `CRYSTAL_KIOSK_APP="does_not_exist"` failed CMake with the supported ID list.
- [x] Generate unsigned per-image deployment metadata; publishing signed release metadata remains deferred to Phase 7.
- [x] `tools/test_build_profile.py` verifies mode/app identity and the image SHA-256 in generated metadata.

**Checkpoint:** Phase 2 passes for the current target matrix. Builds were isolated under `/private/tmp`; no device was flashed.

## Phase 3 — App composition and fixed startup (failure check pending)

Kiosk startup now selects one firmware-owned built-in factory by the validated `CRYSTAL_KIOSK_APP` ID. It skips package catalog mounting/factory binding, requires exactly one available built-in entry in the registry, ignores persisted enable/order values, and logs the selected fixed app. The existing shell starts the sole installed app at index zero, so persisted current-card state cannot select a different app in this profile.

Code/build checks:

- [x] Kiosk firmware links only the selected approved app component plus shared system components.
- [x] The selected app is started after required services are ready; kiosk starts at its sole registry entry.
- [ ] Empty, missing, or failed target startup enters a restricted recovery state (currently standard boot failure handling remains).
- [x] Registry host tests confirm kiosk ignores persisted Personal enable/order state; Personal registry behavior tests still pass.
- [x] Connected P4 Kiosk Clock image booted; serial log reports `Clock lifecycle: onCreate` and `active card 1/1: clock`.
- [ ] Fault-inject missing/failed app and verify restricted recovery; Personal-mode touch/navigation regression remains a hardware check.

**Gate:** boot tests prove one fixed foreground app in Kiosk and normal app selection in Personal, including after factory reset and upgrade. Code/build checks pass; device boot evidence is pending.

**Device checkpoint:** ESP32-P4 revision 1.3. The experimental image was flashed after authorization. Serial logs confirm the fixed Clock app started and the USB package-install transport was disabled. The screen was not independently inspected; touch/button behavior and failure recovery remain open. The log also reported an ESP-Hosted host/coprocessor major-version mismatch before Wi-Fi subsequently acquired an IP; track under Phase 7 qualification.

## Phase 4 — Kiosk interaction and control-plane lockdown (touch passed; service checks pending)

Apply the mode policy in `components/crystal_shell` and at control entry points. Hiding controls is not sufficient if gestures, physical buttons, shell APIs, LAN routes, or USB paths can still invoke them.

Implemented and checked at source/build level:

- [x] Home, app-switch and system Back cannot reveal the launcher; Personal Settings, Developer Tools and app management stay guarded. Phase 4a adds the narrow kiosk Quick Settings/admin surface.
- [x] P4 public long-hold reboot affordance is omitted in kiosk; clear-data and live registry changes are rejected.
- [x] LAN control enable returns false and shell control workers are blocked; kiosk startup skips USB package-install transport.
- [x] Registry host tests reject multiple/package entries and ignore stored Personal ordering/enabled state.
- [x] User-confirmed P4 Clock behavior: Home-pill and card-switch swipes are disabled; Clock app controls work. Earlier Quick Settings testing found no system UI escape.
- [x] Direct LAN negative check: the device was reachable, but TCP port 80 refused the connection (control HTTP server not listening).
- [ ] Hardware-test physical buttons against the selected app's workflow and confirm system Back cannot close the fixed app.
- [ ] Directly probe the USB installer protocol and verify no response; verify customer reboot/log-export paths remain unavailable.
- [ ] Run the complete Personal-mode hardware regression suite.

**Gate:** a customer can operate only the kiosk app's defined workflow; each system input/control path has a passing allow/deny test. Current code/build checks are not a deployment qualification.

## Phase 4a — Kiosk Quick Settings and admin session (implemented 2026-12-11; device qualification open)

This is the code-level map for the approved kiosk configuration surface. The
full policy rationale is in the [design guide](DUAL_MODE_DESIGN_GUIDE.md); the
phasing and tests are in the [revised plan](DUAL_MODE_REVISED_PLAN.md)
(its Phase 3/4.1). The kiosk panel, portable credential component, serial
provisioning/reset path, PIN overlay, restricted settings page, banner and RAM
session timer are implemented. Host tests and P4 Kiosk/Personal and S3 Kiosk
builds pass. The user accepted the P4 PIN and Quick Settings UI on 2026-12-12;
timed-session, lockout and remaining device qualification checks remain open.

Current state: the gesture path classifies the kiosk top-corner pull as
`CrystalGestureOwner::QuickSettings` and calls `create_quick_settings()`.
The locked kiosk panel contains public brightness and volume controls plus
Admin access. A successful PIN returns to the panel, expands it to show Wi-Fi,
Energy Saving, Auto Dimming and Settings, and replaces the same Admin access
tile with Sign out. The small controls share Personal mode's icon rendering;
Wi-Fi shares its icon and connection-status text. Protected controls are hidden
while locked. The Admin mode banner persists when the panel or Settings closes.

1. **Kiosk panel branch** (`crystal_shell.cpp`, `create_quick_settings()`):
   builds the compact locked panel and expands it after unlock. Admin-only
   controls are hidden until unlock; Sign out occupies the Admin access tile.
2. **Admin component** (`components/crystal_admin`): no LVGL dependency.
   PBKDF2-HMAC-SHA256 verify against NVS `crystal_admin`, RAM attempt counter
   with 5-failure/60 s lockout, RAM session flag, first-boot and optional
   GPIO2-at-boot provisioning/reset tokens (serial-console only). GPIO2 must
   not be assumed present — the trigger is conditional on the GPIO being
   configured for the deployment; serial-only consoles request recovery with
   `admin reset`. Status, provisioning and PIN changes use `admin status`,
   `admin provision <token> <new PIN> <repeat PIN>`, and
   `admin change <current PIN> <new PIN> <repeat PIN>`. Cache the credential and attempt state in RAM; no NVS reads from
   LVGL timers.
   The console uses the board's configured primary transport. For UART,
   the admin task routes RX and installs buffered reception if needed. The
   P4 service connector is a CH343 USB-to-UART bridge; it is distinct from
   native USB Serial/JTAG. Personal console configuration is unchanged.
3. **PIN entry overlay** (shell): modal on `lv_layer_top()` titled "Enter
   administrator PIN", custom numeric keypad, masked dots, lockout countdown.
   On success, return to Quick Settings and reveal the admin controls. Show no
   failure count before the first failed PIN; after a failure show the number
   of attempts remaining. The sixth digit submits automatically; the checkmark
   button remains in the keypad. The close button and direct backdrop clicks
   dismiss the overlay.
4. **Settings override checkpoint (2026-12-12)**: `admin_settings_open()`
   retains the authenticated lifecycle and fixed app beneath the overlay, then
   calls the same `settings_populate_options()` as Personal mode. The option
   order, labels, summaries and page callbacks are shared. Existing backend
   guards remain. The subsequent refinement omits only Manage Apps and
   Developer Tools in kiosk builds, retaining all other shared controls.
   Gesture handling and panel creation reject Quick Settings while the
   Settings page stack is nonempty. `close_settings_and_restore_app()` is the exit path.
   See the [handoff](../test-evidence/dual-mode/2026-12-12-personal-settings-override.md).
5. **Admin banner and session**: keep the Admin mode bar above Quick Settings
   and all Settings pages. The session expires after three minutes without
   interaction or at the absolute 30-minute limit, even if activity continues.
   Explicit Sign out, sleep, reboot and app failure end the RAM-only session.
6. **Enforcement points to keep blocked**: `control_panel_start_worker()`
   still returns early in kiosk regardless of session; LAN pairing/enable and
   USB installer stay disabled; `persist_current_card()`/`load_current_index()`
   kiosk guards unchanged; Home/navigation guard unchanged;
   Brookesia HOME bypass handling unchanged (HOME consults no shell hook).
   Timeout while a settings page is open must call
   `close_settings_and_restore_app()`, not just clear the flag.

Host checks pass: `test_kiosk_admin_auth.py`,
`test_kiosk_admin_session.py`, `test_kiosk_quick_settings.py`, and
`test_kiosk_control.py` with admin-session-active variants of each negative
control-plane check. P4 Kiosk/Personal and S3 Kiosk profile builds pass. P4 UI
acceptance is user-confirmed; hardware lockout/session boundaries, authenticated
escape-path checks and S3 device qualification remain open.

## Phase 5 — Service and update security

Design service access from an explicit threat model, then implement the approved method. Define who provisions credentials and keys, how service access is audited, how it expires, and how a device is recovered if service credentials are lost. Review OTA and package signing separately: signature verification says who signed bytes, while policy decides whether those bytes may be installed or run.

Checks:

- [ ] Document physical and network attackers, service roles, key ownership, reset policy, and field-recovery ownership.
- [ ] Provision per-device or deployment-controlled credentials without shared defaults.
- [ ] Define production signing-key custody and image verification for release.
- [ ] Reject unauthorized service, package, downgrade, and firmware-update requests.
- [ ] Test authorized maintenance, revocation/expiry, factory reset, and recovery.

**Gate:** security review accepts the threat model and test results before kiosk mode is described as secured for deployment.

## Phase 6 — Failure handling and recovery

Use existing boot/OTA rollback mechanisms where appropriate, but define kiosk behavior explicitly for a missing app, launch failure, app crash loop, watchdog reset, damaged package storage, and interrupted update. Never fall back to the Personal launcher as a convenience.

Checks:

- [ ] Define bounded retry and crash-loop thresholds.
- [ ] Keep recovery UI restricted and free of customer access to other apps.
- [ ] Verify OTA rollback restores a valid kiosk image and target.
- [ ] Fault-inject power loss during update/storage work and verify recovery.
- [ ] Preserve a documented physical/service recovery route.

**Gate:** fault tests recover within the documented time and never broaden customer privileges.

## Phase 7 — Device qualification and release

Qualify each supported board/target and kiosk app as a deployment unit. Do not infer production readiness from a successful compile or the v0.17.0 development release.

Checks:

- [ ] Clean reproducible builds and signed artifact manifest for both profiles.
- [ ] Touch/button/network/update/reboot and app crash tests on target hardware.
- [ ] Long-duration soak and storage-capacity tests.
- [ ] Security and recovery test reports reviewed.
- [ ] Release notes state target hardware, signing status, and known limitations.

**Gate:** publish only the profiles that have passed their own qualification checklist.


---

## Restored original reference (v0.17.0)

> **Historical reference:** The content below is restored verbatim from the `v0.17.0` release so the original material remains available. It predates the phased implementation and is not evidence that the described APIs, security controls, or behavior existed in the firmware. Check the current phase tracker above and the source tree before using any sample.

# Crystal OS Dual-Mode Code Guide

**Author:** Crystal OS Team
**Created:** 2025-01-23
**Status:** Implementation Reference
**Related:** DUAL_MODE_SYSTEM_ARCHITECTURE.md, DUAL_MODE_DESIGN_GUIDE.md

## 1. Introduction

This guide provides concrete implementation patterns, code examples, and integration points for adding dual-mode support (Personal and Kiosk) to Crystal OS. Follow this guide during implementation to maintain consistency and avoid common pitfalls.

---

## 2. Build Configuration

### 2.1 Kconfig Structure

**File:** `main/Kconfig.projbuild` (or create if doesn't exist)

```kconfig
menu "Crystal OS Deployment"

choice CRYSTAL_DEPLOYMENT_MODE
    prompt "Deployment mode"
    default CRYSTAL_MODE_PERSONAL
    help
        Select deployment mode for this firmware build.

config CRYSTAL_MODE_PERSONAL
    bool "Personal mode (multi-app launcher)"
    help
        Personal device with launcher, multiple apps, full Settings menu.

config CRYSTAL_MODE_KIOSK
    bool "Kiosk mode (single-app appliance)"
    help
        Single-purpose appliance, boots directly into specified app.

endchoice

config CRYSTAL_KIOSK_APP
    string "Kiosk app package ID"
    depends on CRYSTAL_MODE_KIOSK
    default "card_reader"
    help
        Package ID of the app to boot in kiosk mode.
        This app will start immediately after system initialization.

config CRYSTAL_KIOSK_DISABLE_HOME
    bool "Disable Home gesture"
    depends on CRYSTAL_MODE_KIOSK
    default y
    help
        When enabled, Home gesture is completely disabled.
        When disabled, Home gesture is forwarded to the app as onBack().

config CRYSTAL_SETTINGS_ADMIN_LOCK
    bool "Lock advanced settings behind admin authentication"
    depends on CRYSTAL_MODE_KIOSK
    default y
    help
        Requires admin authentication (PIN or web unlock) to access
        advanced settings panels beyond WiFi/Network/System/Display.

endmenu
```

**Integration with existing Kconfig:**

If `main/Kconfig.projbuild` exists, append this menu to it.
If not, create the file (ESP-IDF automatically reads it).

### 2.2 CMakeLists.txt Changes

**File:** `main/CMakeLists.txt`

```cmake
# Existing component requirements
set(CRYSTAL_CORE_COMPONENTS
    crystal_hal
    crystal_shell
    crystal_ui
    crystal_app
    crystal_settings
)

# Conditional app components
set(APP_COMPONENTS "")

if(CONFIG_CRYSTAL_MODE_PERSONAL)
    list(APPEND APP_COMPONENTS
        crystal_launcher
        crystal_script        # Lua apps
        crystal_bus_lite
        crystal_p4_resources
        # Add more personal-mode apps here
    )
elseif(CONFIG_CRYSTAL_MODE_KIOSK)
    # Include only the kiosk target app
    if(CONFIG_CRYSTAL_KIOSK_APP STREQUAL "card_reader")
        list(APPEND APP_COMPONENTS crystal_card_reader)
    endif()
    # Add more kiosk app mappings here
endif()

idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "."
    REQUIRES ${CRYSTAL_CORE_COMPONENTS} ${APP_COMPONENTS}
)
```

### 2.3 Conditional Compilation Macros

**Available macros after Kconfig:**

```cpp
#ifdef CONFIG_CRYSTAL_MODE_PERSONAL
    // Personal mode code
#endif

#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    // Kiosk mode code
#endif

#ifdef CONFIG_CRYSTAL_KIOSK_DISABLE_HOME
    // Home gesture disabled
#endif

#ifdef CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK
    // Admin lock enabled
#endif
```

**Usage guideline:**
- Use at **boundaries only** (shell initialization, settings panel registration)
- **Never** scatter throughout app code
- Prefer runtime checks over compile-time where possible (testability)

---

## 3. Shell Modifications

### 3.1 Header Changes

**File:** `components/crystal_shell/include/crystal_shell.hpp`

Add private methods for mode-specific initialization:

```cpp
class CrystalShell {
public:
    // Existing public API...

private:
    bool initialize();

#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    bool bootKioskMode();
    CrystalApp *kiosk_app_ = nullptr;
#else
    bool bootLauncher();
#endif

    void onHomeGesture();
    void onBackGesture();
    void handleAppCrash(CrystalApp *app);

    // Existing members...
};
```

### 3.2 Initialization Implementation

**File:** `components/crystal_shell/src/crystal_shell.cpp`

```cpp
bool CrystalShell::initialize() {
    ESP_LOGI(TAG, "Crystal Shell initializing...");

    // Common initialization (mode-agnostic)
    if (!hal_.initialize()) {
        ESP_LOGE(TAG, "HAL initialization failed");
        return false;
    }

    if (!initializeServices()) {
        ESP_LOGE(TAG, "Service initialization failed");
        return false;
    }

    registerSettingsOverlay();

    // Mode-specific boot
#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    return bootKioskMode();
#else
    return bootLauncher();
#endif
}
```

### 3.3 Kiosk Mode Boot

```cpp
#ifdef CONFIG_CRYSTAL_MODE_KIOSK

bool CrystalShell::bootKioskMode() {
    const char *app_id = CONFIG_CRYSTAL_KIOSK_APP;
    ESP_LOGI(TAG, "Booting kiosk mode: %s", app_id);

    // Find app manifest
    CrystalPackageManifest manifest;
    if (!registry_.findManifest(app_id, &manifest)) {
        ESP_LOGE(TAG, "Kiosk app not found: %s", app_id);
        showFatalError("Kiosk app missing");
        return false;
    }

    // Create and start app
    CrystalApp *app = createApp(manifest);
    if (!app) {
        ESP_LOGE(TAG, "Failed to create kiosk app: %s", app_id);
        showFatalError("Kiosk app failed");
        return false;
    }

    if (!app->onCreate()) {
        ESP_LOGE(TAG, "Kiosk app onCreate failed: %s", app_id);
        delete app;
        showFatalError("Kiosk app failed");
        return false;
    }

    kiosk_app_ = app;
    current_app_ = app;

    ESP_LOGI(TAG, "Kiosk mode ready: %s", app_id);
    return true;
}

void CrystalShell::showFatalError(const char *message) {
    // Create error screen
    lv_obj_t *error_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(error_screen, lv_color_hex(0x330000), 0);

    lv_obj_t *label = lv_label_create(error_screen);
    lv_label_set_text(label, message);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_obj_center(label);

    lv_scr_load(error_screen);

    // Keep Settings accessible for diagnostics
    // (Settings button still works even in fatal error state)
}

#endif // CONFIG_CRYSTAL_MODE_KIOSK
```

### 3.4 Gesture Handling

```cpp
void CrystalShell::onHomeGesture() {
#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    #ifdef CONFIG_CRYSTAL_KIOSK_DISABLE_HOME
        // Home gesture completely disabled
        ESP_LOGD(TAG, "Home gesture disabled in kiosk mode");
        return;
    #else
        // Forward Home as Back to the app
        ESP_LOGD(TAG, "Forwarding Home as Back to kiosk app");
        if (current_app_) {
            current_app_->onBack();
        }
    #endif
#else
    // Personal mode: return to launcher
    if (settings_overlay_active_) {
        closeSettingsOverlay();
    } else if (current_app_ != launcher_) {
        switchToApp(launcher_);
    }
#endif
}

void CrystalShell::onBackGesture() {
    if (settings_overlay_active_) {
        closeSettingsOverlay();
        return;
    }

#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    // In kiosk mode, Back is always app-internal
    if (current_app_) {
        current_app_->onBack();
    }
#else
    // Personal mode: app handles first, then launcher
    if (current_app_ && !current_app_->onBack()) {
        // App didn't handle back, return to launcher
        if (current_app_ != launcher_) {
            switchToApp(launcher_);
        }
    }
#endif
}
```

### 3.5 Crash Recovery

```cpp
void CrystalShell::handleAppCrash(CrystalApp *app) {
    ESP_LOGE(TAG, "App crashed: %s", app ? app->package_id() : "unknown");

    // Log crash to NVS
    logCrashToNVS(app);

#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    // Kiosk mode: restart the app
    static int consecutive_crashes = 0;
    static int64_t last_crash_us = 0;
    int64_t now_us = esp_timer_get_time();

    if (now_us - last_crash_us < 60000000) { // Within 60 seconds
        consecutive_crashes++;
    } else {
        consecutive_crashes = 1;
    }
    last_crash_us = now_us;

    if (consecutive_crashes >= 3) {
        ESP_LOGE(TAG, "3 consecutive crashes, entering safe mode");
        showSafeMode("App repeatedly crashed");
        return;
    }

    // Brief delay to avoid tight crash loop
    ESP_LOGI(TAG, "Restarting kiosk app in 1 second...");
    vTaskDelay(pdMS_TO_TICKS(1000));

    app->onDestroy();
    if (!app->onCreate()) {
        ESP_LOGE(TAG, "Kiosk app restart failed");
        showSafeMode("App failed to restart");
    }
#else
    // Personal mode: return to launcher
    app->onDestroy();
    switchToApp(launcher_);
    showToast("App crashed");
#endif
}

#ifdef CONFIG_CRYSTAL_MODE_KIOSK
void CrystalShell::showSafeMode(const char *reason) {
    // Similar to showFatalError but with restart button
    lv_obj_t *safe_screen = lv_obj_create(NULL);
    // ... create UI with device ID, reason, Settings button, Restart button
    lv_scr_load(safe_screen);
}
#endif
```

---

## 4. Settings Overlay Modifications

### 4.1 Panel Registration

**File:** `components/crystal_settings/src/crystal_settings.cpp`

```cpp
void CrystalSettings::populatePanels() {
    // Essential panels (always present in both modes)
    addPanel("WiFi", LV_SYMBOL_WIFI, [this]() { return createWiFiPanel(); });
    addPanel("Network", LV_SYMBOL_UPLOAD, [this]() { return createNetworkPanel(); });
    addPanel("System", LV_SYMBOL_SETTINGS, [this]() { return createSystemPanel(); });
    addPanel("Display", LV_SYMBOL_IMAGE, [this]() { return createDisplayPanel(); });

#ifndef CONFIG_CRYSTAL_MODE_KIOSK
    // Personal mode: full menu
    addPanel("Apps", LV_SYMBOL_LIST, [this]() { return createAppsPanel(); });
    addPanel("Language", LV_SYMBOL_HOME, [this]() { return createLanguagePanel(); });
    addPanel("Gestures", "👆", [this]() { return createGesturesPanel(); });
    addPanel("Developer", LV_SYMBOL_WARNING, [this]() { return createDeveloperPanel(); });
#else
    // Kiosk mode: admin unlock panel
    #ifdef CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK
        addPanel("Admin", LV_SYMBOL_EYE_CLOSE, [this]() { return createAdminUnlockPanel(); });
    #else
        // Admin lock disabled: show advanced panels directly
        addPanel("Advanced", LV_SYMBOL_SETTINGS, [this]() { return createAdvancedPanel(); });
    #endif
#endif
}
```

### 4.2 Admin Authentication Class

**File:** `components/crystal_settings/include/crystal_admin_auth.hpp`

```cpp
#pragma once

#ifdef CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK

#include <string>
#include <functional>
#include "lvgl.h"

class AdminAuth {
public:
    using UnlockCallback = std::function<void()>;
    using LockCallback = std::function<void()>;

    AdminAuth();
    ~AdminAuth();

    bool isUnlocked() const { return unlocked_; }

    // PIN authentication
    bool unlockWithPIN(const char *pin);
    bool setPIN(const char *new_pin);

    // Web token authentication
    bool unlockWithWebToken(const char *token);
    bool generateWebToken(char *out_token, size_t len); // For web portal

    // Session management
    void lock();
    void startInactivityTimer();
    void resetInactivityTimer();

    // Callbacks
    void setUnlockCallback(UnlockCallback cb) { unlock_cb_ = cb; }
    void setLockCallback(LockCallback cb) { lock_cb_ = cb; }

private:
    bool unlocked_ = false;
    lv_timer_t *inactivity_timer_ = nullptr;
    UnlockCallback unlock_cb_;
    LockCallback lock_cb_;

    static constexpr uint32_t kInactivityTimeoutMs = 300000; // 5 minutes
    static constexpr const char *kNvsNamespace = "crystal_admin";
    static constexpr const char *kPinKey = "admin_pin";
    static constexpr const char *kWebTokenKey = "web_token";
    static constexpr const char *kWebTokenTTLKey = "token_ttl";

    bool readPINHash(uint8_t *hash, size_t len);
    bool writePINHash(const uint8_t *hash, size_t len);
    bool verifyWebTokenTTL();

    static void inactivityTimerCallback(lv_timer_t *timer);
};

#endif // CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK
```

**File:** `components/crystal_settings/src/crystal_admin_auth.cpp`

```cpp
#ifdef CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK

#include "crystal_admin_auth.hpp"
#include "nvs_flash.h"
#include "nvs.h"
#include "mbedtls/sha256.h"
#include "esp_random.h"
#include "esp_log.h"
#include <cstring>
#include <ctime>

static const char *TAG = "AdminAuth";

AdminAuth::AdminAuth() {}

AdminAuth::~AdminAuth() {
    if (inactivity_timer_) {
        lv_timer_del(inactivity_timer_);
    }
}

bool AdminAuth::unlockWithPIN(const char *pin) {
    if (!pin || strlen(pin) == 0) return false;

    // Hash entered PIN
    uint8_t entered_hash[32];
    mbedtls_sha256((const unsigned char*)pin, strlen(pin), entered_hash, 0);

    // Read stored hash
    uint8_t stored_hash[32];
    if (!readPINHash(stored_hash, sizeof(stored_hash))) {
        ESP_LOGW(TAG, "No PIN set, using factory default");
        // Factory default: hash of "000000"
        const char *default_pin = "000000";
        mbedtls_sha256((const unsigned char*)default_pin, strlen(default_pin), stored_hash, 0);
    }

    // Compare
    if (memcmp(entered_hash, stored_hash, sizeof(entered_hash)) == 0) {
        unlocked_ = true;
        startInactivityTimer();
        if (unlock_cb_) unlock_cb_();
        ESP_LOGI(TAG, "Admin unlocked via PIN");
        return true;
    }

    ESP_LOGW(TAG, "Incorrect PIN");
    return false;
}

bool AdminAuth::setPIN(const char *new_pin) {
    if (!new_pin || strlen(new_pin) < 4 || strlen(new_pin) > 16) {
        ESP_LOGE(TAG, "Invalid PIN length (must be 4-16 chars)");
        return false;
    }

    uint8_t hash[32];
    mbedtls_sha256((const unsigned char*)new_pin, strlen(new_pin), hash, 0);

    return writePINHash(hash, sizeof(hash));
}

bool AdminAuth::unlockWithWebToken(const char *token) {
    if (!token) return false;

    // Check TTL
    if (!verifyWebTokenTTL()) {
        ESP_LOGW(TAG, "Web token expired");
        return false;
    }

    // Read stored token
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }

    char stored_token[64] = {0};
    size_t len = sizeof(stored_token);
    esp_err_t err = nvs_get_str(handle, kWebTokenKey, stored_token, &len);
    nvs_close(handle);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "No web token available");
        return false;
    }

    // Compare tokens
    if (strcmp(token, stored_token) == 0) {
        unlocked_ = true;
        startInactivityTimer();
        if (unlock_cb_) unlock_cb_();

        // Clear token after use
        nvs_open(kNvsNamespace, NVS_READWRITE, &handle);
        nvs_erase_key(handle, kWebTokenKey);
        nvs_erase_key(handle, kWebTokenTTLKey);
        nvs_commit(handle);
        nvs_close(handle);

        ESP_LOGI(TAG, "Admin unlocked via web token");
        return true;
    }

    ESP_LOGW(TAG, "Incorrect web token");
    return false;
}

bool AdminAuth::generateWebToken(char *out_token, size_t len) {
    if (!out_token || len < 7) return false;

    // Generate random 32-bit value
    uint32_t random = esp_random();

    // Convert to 6-digit code (000000-999999)
    snprintf(out_token, len, "%06u", random % 1000000);

    // Store token with TTL
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }

    time_t ttl = time(nullptr) + 300; // 5 minutes from now
    nvs_set_str(handle, kWebTokenKey, out_token);
    nvs_set_i64(handle, kWebTokenTTLKey, ttl);
    nvs_commit(handle);
    nvs_close(handle);

    ESP_LOGI(TAG, "Web token generated, expires in 5 minutes");
    return true;
}

void AdminAuth::lock() {
    if (!unlocked_) return;

    unlocked_ = false;
    if (inactivity_timer_) {
        lv_timer_del(inactivity_timer_);
        inactivity_timer_ = nullptr;
    }
    if (lock_cb_) lock_cb_();
    ESP_LOGI(TAG, "Admin locked");
}

void AdminAuth::startInactivityTimer() {
    if (inactivity_timer_) {
        lv_timer_reset(inactivity_timer_);
    } else {
        inactivity_timer_ = lv_timer_create(inactivityTimerCallback, kInactivityTimeoutMs, this);
        lv_timer_set_repeat_count(inactivity_timer_, 1);
    }
}

void AdminAuth::resetInactivityTimer() {
    if (inactivity_timer_) {
        lv_timer_reset(inactivity_timer_);
    }
}

void AdminAuth::inactivityTimerCallback(lv_timer_t *timer) {
    auto *auth = static_cast<AdminAuth*>(timer->user_data);
    auth->lock();
}

bool AdminAuth::readPINHash(uint8_t *hash, size_t len) {
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }

    size_t actual_len = len;
    esp_err_t err = nvs_get_blob(handle, kPinKey, hash, &actual_len);
    nvs_close(handle);

    return (err == ESP_OK && actual_len == len);
}

bool AdminAuth::writePINHash(const uint8_t *hash, size_t len) {
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }

    esp_err_t err = nvs_set_blob(handle, kPinKey, hash, len);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    nvs_close(handle);

    return err == ESP_OK;
}

bool AdminAuth::verifyWebTokenTTL() {
    nvs_handle_t handle;
    if (nvs_open(kNvsNamespace, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }

    int64_t ttl = 0;
    esp_err_t err = nvs_get_i64(handle, kWebTokenTTLKey, &ttl);
    nvs_close(handle);

    if (err != ESP_OK) return false;

    return time(nullptr) < ttl;
}

#endif // CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK
```

### 4.3 Admin Unlock Panel UI

**File:** `components/crystal_settings/src/crystal_settings_panels.cpp`

```cpp
#ifdef CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK

lv_obj_t* CrystalSettings::createAdminUnlockPanel() {
    lv_obj_t *panel = lv_obj_create(NULL);
    lv_obj_set_size(panel, LV_PCT(100), LV_PCT(100));

    if (admin_auth_.isUnlocked()) {
        // Already unlocked: show advanced panels
        return createAdminPanelList();
    }

    // Show PIN entry screen
    lv_obj_t *title = lv_label_create(panel);
    lv_label_set_text(title, "Admin Authentication");
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 20);

    lv_obj_t *pin_label = lv_label_create(panel);
    lv_label_set_text(pin_label, "Enter Admin PIN");
    lv_obj_align(pin_label, LV_ALIGN_CENTER, 0, -120);

    // PIN dots display
    static char pin_buffer[17] = {0};
    static int pin_len = 0;

    lv_obj_t *dots = lv_label_create(panel);
    lv_label_set_text(dots, "");
    lv_obj_set_style_text_font(dots, &lv_font_montserrat_32, 0);
    lv_obj_align(dots, LV_ALIGN_CENTER, 0, -60);

    // Keypad
    lv_obj_t *keypad = lv_obj_create(panel);
    lv_obj_set_size(keypad, 240, 320);
    lv_obj_align(keypad, LV_ALIGN_CENTER, 0, 60);
    lv_obj_set_flex_flow(keypad, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(keypad, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    auto update_dots = [dots]() {
        static char dot_str[17];
        for (int i = 0; i < pin_len; i++) {
            dot_str[i] = '●';
        }
        dot_str[pin_len] = '\0';
        lv_label_set_text(dots, dot_str);
    };

    auto digit_handler = [this, dots, update_dots](lv_event_t *e) {
        lv_obj_t *btn = lv_event_get_target(e);
        const char *digit = lv_label_get_text(lv_obj_get_child(btn, 0));

        if (pin_len < 16) {
            pin_buffer[pin_len++] = digit[0];
            update_dots();
        }
    };

    // Number buttons 1-9, 0
    for (int i = 1; i <= 9; i++) {
        lv_obj_t *btn = lv_btn_create(keypad);
        lv_obj_set_size(btn, 70, 70);
        lv_obj_t *label = lv_label_create(btn);
        lv_label_set_text_fmt(label, "%d", i);
        lv_obj_center(label);
        lv_obj_add_event_cb(btn, digit_handler, LV_EVENT_CLICKED, nullptr);
    }

    // Backspace button
    lv_obj_t *back_btn = lv_btn_create(keypad);
    lv_obj_set_size(back_btn, 70, 70);
    lv_obj_t *back_label = lv_label_create(back_btn);
    lv_label_set_text(back_label, LV_SYMBOL_BACKSPACE);
    lv_obj_center(back_label);
    lv_obj_add_event_cb(back_btn, [dots, update_dots](lv_event_t *e) {
        if (pin_len > 0) {
            pin_buffer[--pin_len] = '\0';
            update_dots();
        }
    }, LV_EVENT_CLICKED, nullptr);

    // 0 button
    lv_obj_t *zero_btn = lv_btn_create(keypad);
    lv_obj_set_size(zero_btn, 70, 70);
    lv_obj_t *zero_label = lv_label_create(zero_btn);
    lv_label_set_text(zero_label, "0");
    lv_obj_center(zero_label);
    lv_obj_add_event_cb(zero_btn, digit_handler, LV_EVENT_CLICKED, nullptr);

    // Check button
    lv_obj_t *check_btn = lv_btn_create(keypad);
    lv_obj_set_size(check_btn, 70, 70);
    lv_obj_t *check_label = lv_label_create(check_btn);
    lv_label_set_text(check_label, LV_SYMBOL_OK);
    lv_obj_center(check_label);
    lv_obj_add_event_cb(check_btn, [this, dots](lv_event_t *e) {
        if (admin_auth_.unlockWithPIN(pin_buffer)) {
            // Success: refresh settings to show new panels
            refreshPanelList();
        } else {
            // Error feedback
            lv_label_set_text(dots, "✗ Incorrect PIN");
            lv_obj_set_style_text_color(dots, lv_color_hex(0xFF0000), 0);
            pin_len = 0;
            memset(pin_buffer, 0, sizeof(pin_buffer));
        }
    }, LV_EVENT_CLICKED, nullptr);

    // Web portal hint
    lv_obj_t *hint = lv_label_create(panel);
    lv_label_set_text(hint, "Can't access? Use web portal");
    lv_obj_set_style_text_color(hint, lv_palette_main(LV_PALETTE_GREY), 0);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -20);

    return panel;
}

lv_obj_t* CrystalSettings::createAdminPanelList() {
    // Show advanced panels when unlocked
    lv_obj_t *list = lv_list_create(NULL);

    lv_list_add_btn(list, LV_SYMBOL_SETTINGS, "Advanced Settings");
    lv_list_add_btn(list, LV_SYMBOL_REFRESH, "Restart Device");
    lv_list_add_btn(list, LV_SYMBOL_FILE, "Logs & Diagnostics");

    // Lock button at bottom
    lv_obj_t *lock_btn = lv_list_add_btn(list, LV_SYMBOL_EYE_CLOSE, "Lock Admin Access");
    lv_obj_add_event_cb(lock_btn, [this](lv_event_t *e) {
        admin_auth_.lock();
        refreshPanelList();
    }, LV_EVENT_CLICKED, nullptr);

    return list;
}

#endif // CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK
```

---

## 5. App Registration

### 5.1 Main Registration Function

**File:** `main/main.cpp`

```cpp
#include "crystal_shell.hpp"

#ifdef CONFIG_CRYSTAL_MODE_PERSONAL
#include "crystal_launcher.hpp"
#include "crystal_bus_lite.hpp"
#include "crystal_p4_resources.hpp"
// Include other personal-mode apps
#endif

#ifdef CONFIG_CRYSTAL_MODE_KIOSK
#if defined(CONFIG_CRYSTAL_KIOSK_APP) && !defined(CONFIG_CRYSTAL_KIOSK_APP_CUSTOM)
    // Include kiosk app based on config
    #if CONFIG_CRYSTAL_KIOSK_APP == "card_reader"
        #include "crystal_card_reader.hpp"
    #endif
#endif
#endif

void registerApps(CrystalShell &shell) {
#ifdef CONFIG_CRYSTAL_MODE_PERSONAL
    // Register all apps for personal mode
    shell.registerAppFactory("launcher", []() -> CrystalApp* {
        return new LauncherApp();
    });
    shell.registerAppFactory("bus_lite", []() -> CrystalApp* {
        return new BusLiteApp();
    });
    shell.registerAppFactory("p4_resources", []() -> CrystalApp* {
        return new P4ResourcesApp();
    });
    // Register more apps...

#elif defined(CONFIG_CRYSTAL_MODE_KIOSK)
    // Register only the kiosk app
    const char *app_id = CONFIG_CRYSTAL_KIOSK_APP;

    if (strcmp(app_id, "card_reader") == 0) {
        shell.registerAppFactory(app_id, []() -> CrystalApp* {
            return new CardReaderApp();
        });
    }
    // Add more kiosk app mappings here

#endif
}

extern "C" void app_main() {
    CrystalShell shell;
    registerApps(shell);

    if (!shell.initialize()) {
        ESP_LOGE("main", "Shell initialization failed");
        return;
    }

    shell.run(); // Enter event loop
}
```

---

## 6. Testing Infrastructure

### 6.1 Unit Test Setup

**File:** `components/crystal_shell/test/test_dual_mode.cpp`

```cpp
#include "unity.h"
#include "crystal_shell.hpp"

TEST_CASE("Personal mode boots to launcher", "[shell][personal]") {
#ifdef CONFIG_CRYSTAL_MODE_PERSONAL
    CrystalShell shell;
    // Mock HAL, services
    TEST_ASSERT_TRUE(shell.initialize());
    TEST_ASSERT_EQUAL_PTR(shell.currentApp(), shell.launcher());
#else
    TEST_IGNORE_MESSAGE("Test only for personal mode");
#endif
}

TEST_CASE("Kiosk mode boots to target app", "[shell][kiosk]") {
#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    CrystalShell shell;
    shell.registerAppFactory(CONFIG_CRYSTAL_KIOSK_APP, []() -> CrystalApp* {
        return new MockKioskApp();
    });
    TEST_ASSERT_TRUE(shell.initialize());
    TEST_ASSERT_NOT_NULL(shell.currentApp());
    TEST_ASSERT_EQUAL_STRING(CONFIG_CRYSTAL_KIOSK_APP, shell.currentApp()->packageId());
#else
    TEST_IGNORE_MESSAGE("Test only for kiosk mode");
#endif
}

TEST_CASE("Home gesture disabled in kiosk mode", "[shell][kiosk]") {
#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    #ifdef CONFIG_CRYSTAL_KIOSK_DISABLE_HOME
        CrystalShell shell;
        // Setup...
        shell.onHomeGesture();
        // Assert app didn't change
        TEST_ASSERT_EQUAL_PTR(shell.currentApp(), original_app);
    #endif
#endif
}
```

### 6.2 Integration Test Script

**File:** `tools/test_dual_mode.py`

```python
#!/usr/bin/env python3
"""Test dual-mode builds and functionality."""

import subprocess
import sys
import os

def build_and_test(mode):
    """Build firmware in specified mode and run tests."""
    print(f"\n{'='*60}")
    print(f"Testing {mode.upper()} mode")
    print(f"{'='*60}\n")

    # Set Kconfig
    if mode == "personal":
        subprocess.run(["idf.py", "set-target", "esp32s3"], check=True)
        # Set CONFIG_CRYSTAL_MODE_PERSONAL via menuconfig or sdkconfig
    elif mode == "kiosk":
        subprocess.run(["idf.py", "set-target", "esp32s3"], check=True)
        # Set CONFIG_CRYSTAL_MODE_KIOSK via menuconfig or sdkconfig

    # Build
    result = subprocess.run(["idf.py", "build"], capture_output=True)
    if result.returncode != 0:
        print(f"❌ {mode} mode build failed")
        print(result.stderr.decode())
        return False

    print(f"✅ {mode} mode build succeeded")

    # Flash and monitor (optional)
    # subprocess.run(["idf.py", "-p", "/dev/ttyUSB0", "flash", "monitor"])

    return True

if __name__ == "__main__":
    modes = ["personal", "kiosk"]

    for mode in modes:
        if not build_and_test(mode):
            sys.exit(1)

    print("\n✅ All dual-mode tests passed!")
```

---

## 7. Memory Management

### 7.1 PSRAM Allocation for Admin Features

**File:** `components/crystal_settings/src/crystal_admin_auth.cpp`

For large buffers (e.g., web token storage), prefer PSRAM:

```cpp
#include "esp_heap_caps.h"

void* AdminAuth::allocateBuffer(size_t size) {
    // Try PSRAM first
    void *buf = heap_caps_malloc(size, MALLOC_CAP_SPIRAM);
    if (!buf) {
        // Fallback to DRAM
        buf = heap_caps_malloc(size, MALLOC_CAP_8BIT);
    }
    return buf;
}
```

### 7.2 Stack Size for Kiosk App

Kiosk apps may need larger stacks for SFTP/TLS:

**File:** `components/crystal_card_reader/src/card_reader_app.cpp`

```cpp
void CardReaderApp::startSFTPTask() {
    xTaskCreatePinnedToCore(
        sftpTaskEntry,
        "sftp",
        8192,  // 8 KB stack (larger than default)
        this,
        5,     // Priority
        &sftp_task_,
        1      // Core 1 (app core)
    );
}
```

---

## 8. Build Recipes

### 8.1 Personal Mode sdkconfig

**File:** `sdkconfig.personal` (checked into repo)

```ini
CONFIG_CRYSTAL_MODE_PERSONAL=y
# CONFIG_CRYSTAL_MODE_KIOSK is not set

# Include all apps
CONFIG_CRYSTAL_LAUNCHER=y
CONFIG_CRYSTAL_BUS_LITE=y
CONFIG_CRYSTAL_P4_RESOURCES=y
CONFIG_CRYSTAL_LUA_RUNTIME=y

# Full feature set
CONFIG_LVGL_USE_PERF_MONITOR=y
```

### 8.2 Kiosk Mode sdkconfig

**File:** `sdkconfig.kiosk_card_reader` (checked into repo)

```ini
# CONFIG_CRYSTAL_MODE_PERSONAL is not set
CONFIG_CRYSTAL_MODE_KIOSK=y
CONFIG_CRYSTAL_KIOSK_APP="card_reader"
CONFIG_CRYSTAL_KIOSK_DISABLE_HOME=y
CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK=y

# Only card reader app
CONFIG_CRYSTAL_CARD_READER=y

# Security features
CONFIG_NVS_ENCRYPTION=y
CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC=n
CONFIG_MBEDTLS_DEFAULT_MEM_ALLOC=y

# Optimization
CONFIG_COMPILER_OPTIMIZATION_SIZE=y
```

### 8.3 Build Script

**File:** `build_modes.sh`

```bash
#!/bin/bash
set -e

MODE=$1

if [ "$MODE" == "personal" ]; then
    echo "Building Personal mode..."
    cp sdkconfig.personal sdkconfig
elif [ "$MODE" == "kiosk" ]; then
    echo "Building Kiosk mode (card reader)..."
    cp sdkconfig.kiosk_card_reader sdkconfig
else
    echo "Usage: $0 {personal|kiosk}"
    exit 1
fi

idf.py build

echo "Build complete: $MODE mode"
```

---

## 9. Debugging

### 9.1 Mode Verification at Runtime

Add a diagnostic command to verify mode:

**File:** `components/crystal_shell/src/crystal_shell.cpp`

```cpp
void CrystalShell::printModeInfo() {
#ifdef CONFIG_CRYSTAL_MODE_PERSONAL
    ESP_LOGI(TAG, "Deployment: Personal Mode");
#elif defined(CONFIG_CRYSTAL_MODE_KIOSK)
    ESP_LOGI(TAG, "Deployment: Kiosk Mode");
    ESP_LOGI(TAG, "Kiosk App: %s", CONFIG_CRYSTAL_KIOSK_APP);
    #ifdef CONFIG_CRYSTAL_KIOSK_DISABLE_HOME
        ESP_LOGI(TAG, "Home Gesture: Disabled");
    #else
        ESP_LOGI(TAG, "Home Gesture: Forwarded to app");
    #endif
    #ifdef CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK
        ESP_LOGI(TAG, "Settings: Admin-locked");
    #else
        ESP_LOGI(TAG, "Settings: Open");
    #endif
#endif
}
```

Call in `initialize()` to log mode on boot.

### 9.2 Admin Auth Debugging

**File:** `components/crystal_settings/src/crystal_admin_auth.cpp`

```cpp
void AdminAuth::debugDump() {
    ESP_LOGI(TAG, "Admin Auth Debug:");
    ESP_LOGI(TAG, "  Unlocked: %s", unlocked_ ? "YES" : "NO");

    if (inactivity_timer_) {
        uint32_t remaining_ms = lv_timer_get_time_until_next(inactivity_timer_);
        ESP_LOGI(TAG, "  Timeout: %u ms remaining", remaining_ms);
    }

    // Check NVS
    uint8_t hash[32];
    if (readPINHash(hash, sizeof(hash))) {
        ESP_LOGI(TAG, "  PIN: Set");
    } else {
        ESP_LOGI(TAG, "  PIN: Not set (using factory default)");
    }

    if (verifyWebTokenTTL()) {
        ESP_LOGI(TAG, "  Web Token: Valid");
    } else {
        ESP_LOGI(TAG, "  Web Token: Expired or not set");
    }
}
```

---

## 10. Common Pitfalls

### 10.1 Pitfall: Forgetting Mode Guard

❌ **Wrong:**

```cpp
void SomeFeature::doSomething() {
    // This code assumes launcher exists
    shell.switchToLauncher();
}
```

✅ **Right:**

```cpp
void SomeFeature::doSomething() {
#ifdef CONFIG_CRYSTAL_MODE_PERSONAL
    shell.switchToLauncher();
#else
    // In kiosk mode, there is no launcher
    ESP_LOGW(TAG, "Launcher not available in kiosk mode");
#endif
}
```

### 10.2 Pitfall: Hardcoded App IDs

❌ **Wrong:**

```cpp
#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    shell.registerApp("card_reader", ...);
#endif
```

✅ **Right:**

```cpp
#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    shell.registerApp(CONFIG_CRYSTAL_KIOSK_APP, ...);
#endif
```

### 10.3 Pitfall: Missing Admin Lock Check

❌ **Wrong:**

```cpp
// Always show advanced panel
addPanel("Advanced", createAdvancedPanel);
```

✅ **Right:**

```cpp
#ifdef CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK
    if (admin_auth_.isUnlocked()) {
        addPanel("Advanced", createAdvancedPanel);
    }
#else
    addPanel("Advanced", createAdvancedPanel);
#endif
```

---

## 11. Checklist for Implementation

### Phase 1: Kconfig Setup
- [ ] Create `main/Kconfig.projbuild` with mode selection
- [ ] Add kiosk app ID configuration
- [ ] Add Home gesture disable option
- [ ] Add admin lock option

### Phase 2: Shell Modifications
- [ ] Add `bootKioskMode()` method
- [ ] Modify `initialize()` to branch by mode
- [ ] Update `onHomeGesture()` with mode checks
- [ ] Update `onBackGesture()` with mode checks
- [ ] Implement crash recovery for kiosk mode

### Phase 3: Settings Overlay
- [ ] Conditional panel registration
- [ ] Create `AdminAuth` class
- [ ] Implement PIN entry UI
- [ ] Implement web token unlock
- [ ] Add inactivity timer
- [ ] Add lock/unlock callbacks

### Phase 4: Build System
- [ ] Update `main/CMakeLists.txt` for conditional components
- [ ] Create `sdkconfig.personal`
- [ ] Create `sdkconfig.kiosk_card_reader`
- [ ] Create build script

### Phase 5: Testing
- [ ] Unit tests for mode selection
- [ ] Unit tests for admin auth
- [ ] Integration test: build both modes
- [ ] Hardware test: flash and verify each mode
- [ ] Test admin unlock flow (PIN + web token)

---

## 12. Summary

**Code changes required:**
- Kconfig: ~50 lines
- Shell: ~200 lines
- Settings: ~150 lines
- Admin Auth: ~300 lines
- Build files: ~50 lines
- **Total: ~750 lines**

**New files:**
- `main/Kconfig.projbuild`
- `components/crystal_settings/include/crystal_admin_auth.hpp`
- `components/crystal_settings/src/crystal_admin_auth.cpp`
- `sdkconfig.personal`
- `sdkconfig.kiosk_card_reader`
- `build_modes.sh`

**Modified files:**
- `main/CMakeLists.txt`
- `main/main.cpp`
- `components/crystal_shell/include/crystal_shell.hpp`
- `components/crystal_shell/src/crystal_shell.cpp`
- `components/crystal_settings/src/crystal_settings.cpp`
- `components/crystal_settings/src/crystal_settings_panels.cpp`

**Next steps:**
1. Implement Kconfig structure
2. Modify shell initialization
3. Add admin authentication
4. Test both modes
5. Document any deviations from this guide

---

**End of Code Guide**
