# Crystal OS Dual-Mode System Architecture

> **2026-12-10 device update:** P4 real failed startup, three STOP retries, three panic retries and final Clock healthy-minute checks pass. The user confirmed the restricted service screen. [Evidence](../test-evidence/dual-mode/2026-12-10-p4-recovery.txt). Card reader migration is parked until dual-mode setup is finished; remaining physical/S3/service/OTA/release qualification stays open.

> **Active work queue:** [Revised implementation plan](DUAL_MODE_REVISED_PLAN.md) and [status](IMPLEMENTATION_STATUS.md). This document preserves the deployment contract and earlier implementation evidence; its phase numbers differ from the revised plan.

**Status:** Phases 1–2 complete; Phase 3 P4 boot and failed-start checks pass; Phases 4/6 qualification in progress
**Reviewed:** 2026-12-10
**Scope:** Personal multi-app firmware and fixed-app kiosk firmware

This document records the deployment contract and earlier dual-mode phase evidence. Use the revised implementation plan for the active work queue. The companion [design guide](DUAL_MODE_DESIGN_GUIDE.md) defines user-visible behavior and security boundaries. The [code guide](DUAL_MODE_CODE_GUIDE.md) maps the phases to the current source tree and their verification gates.

Examples and implementation instructions in the earlier versions of these documents were proposals, not existing project APIs. They have been checked against the repository and replaced where they described nonexistent components or unsafe kiosk behavior.

## Deployment contract

- A deployment mode is selected when building and signing firmware. A running device cannot switch itself between Personal and Kiosk modes.
- Personal mode keeps the current multi-app experience and remains the default profile.
- Kiosk mode starts one explicitly selected, firmware-approved application and does not expose a launcher or ordinary-user system controls that can leave that application.
- The kiosk application must be built into the firmware allowlist for the selected target. A package found in writable app storage is not sufficient authority to become the kiosk application.
- Maintenance is a separate, controlled service operation. A kiosk screen PIN, a hidden gesture, or an unauthenticated local web portal is not a security boundary.
- Recovery must restore service without exposing the normal launcher or giving a public user app-management access.

“ATM-style” describes the fixed-purpose interaction model. It does not claim that Crystal OS is suitable for payment terminals or certified financial equipment. That requires a separate threat model, hardware security review, and operational certification.

## Repository baseline (Phase 1 evidence, at v0.17.0)

The implementation plan is based on the current source, not the earlier example code. The [requirements reconciliation ledger](DUAL_MODE_REQUIREMENTS_RECONCILIATION.md) maps the substantive material from every restored guide section to a phase or records why a historical proposal is replaced/deferred:

- [`main/main.cpp`](../../main/main.cpp) creates an `ESP_Brookesia_Phone`, registers built-in `dev_tester`, `clock`, `weather`, and `calculator` apps (plus `video` on P4), restores the package catalog, then starts `crystal_shell`.
- [`main/CMakeLists.txt`](../../main/CMakeLists.txt) currently links the multi-app components into the firmware. P4 additionally links `video_app`. There is no `card_reader` app in this repository.
- [`components/crystal_registry`](../../components/crystal_registry) combines the firmware catalog with installed packages and persists app enable/order state.
- [`components/crystal_shell`](../../components/crystal_shell) owns app navigation, gestures, Quick Settings, Settings pages, and app controls. There is no `CrystalShell` class or separate `crystal_settings` component as described by the old examples.
- [`components/crystal_control`](../../components/crystal_control) can expose authenticated LAN management routes and a USB package-install transport. Main currently starts the USB transport. These paths must be considered explicitly in kiosk policy.
- At the v0.17.0 baseline, project Kconfig had no deployment-mode choice. Phase 2 added `main/Kconfig.projbuild`; the root project retains `sdkconfig.defaults` for the default Personal profile.
- The public v0.17.0 release is an ESP32-P4 development release. Physical interaction and production signing qualification remain release limitations; kiosk mode is not part of that release.

Phase 1 itself made no firmware changes. Phase 2 adds explicit profiles, Phase 3 selects one firmware-owned app for kiosk startup, and Phase 4 now has initial UI and service guards. The current firmware state and remaining limitations are recorded under the phase tracker below.

## Phased implementation and visible gates

Each phase has an owner-visible status and an exit check. A phase is marked **Complete** only when its listed checks have evidence recorded in the code review or release record. The next phase starts after the current gate is reviewed.

| Phase | Scope | Status | Exit check |
|---|---|---|---|
| 1. Baseline and deployment contract | Verify current architecture; settle Personal/Kiosk guarantees and security boundary; trace the restored guide requirements | **Complete** | Source paths checked; historical snippets are not treated as APIs; every substantive guide area maps to a phase or explicit disposition in the reconciliation ledger |
| 2. Build profiles | Add a default Personal profile and explicit experimental Kiosk profile; validate kiosk app ID against compiled factories; create isolated build directories/configs and image metadata | **Complete** | P4 and S3 Personal/Kiosk clean builds pass; default Personal selection confirmed; invalid kiosk app fails configuration; image metadata identifies mode and hash |
| 3. App composition and fixed startup | Build only the approved kiosk app; bypass persisted launcher ordering; start it after services; fail safely if unavailable | **P4 boot and real failed-start checks pass; remaining target qualification open** | S3/P4 build map and registry checks pass; device boot confirms the fixed target; fault tests confirm restricted failure behavior |
| 4. Kiosk interaction and control-plane lockdown | Remove launcher/navigation escape paths and ordinary access to Settings, app management, pairing/local management, USB package install, and developer actions | **In progress — P4 swipe/app-control and LAN checks pass; USB and broader qualification open** | Hardware input tests and LAN/USB negative tests show no public route out of the kiosk app; Personal regressions pass |
| 5. Service and update security | Define authenticated service entry, controlled maintenance, signed update policy, and production key handling | Planned | Threat-model review; unauthorized maintenance/update attempts rejected; authorized service procedure documented and tested |
| 6. Failure handling and recovery | Handle missing app, crash loops, watchdog resets, power loss, and failed OTA without exposing Personal mode | Implemented retry budget/restricted screen; P4 fault checks pass; S3/power-loss/OTA qualification open | Fault-injection and recovery tests pass; every failure has a bounded, documented recovery path |
| 7. Device qualification and release | Test Personal and Kiosk images on supported hardware; soak, security, and release checks | Planned | Hardware matrix, soak results, signed artifacts, checksums, rollback test, and known limits published |

### Phase 1 completion record

**Completed 2026-12-10.** The three supplied guides were checked against `main/main.cpp`, `main/CMakeLists.txt`, the registry, shell, and control components. The resulting deployment contract deliberately keeps admin/service access out of the public kiosk UI. It also identifies dynamic package installation and USB developer upload as explicit lockdown work, rather than assuming that hiding the launcher is sufficient.

**Current phase:** Phase 4 — in progress; P4 checkpoint captured in v0.18.0.
**Next checks:** Complete Personal physical regression, USB installer negative check, and remaining S3/service/OTA qualification.
**Device checkpoint:** On the connected ESP32-P4 revision 1.3, the Kiosk Clock image booted; logs show `Clock lifecycle: onCreate`, `active card 1/1: clock`, and USB package-install transport disabled. Wi-Fi later acquired an IP despite an ESP-Hosted host/coprocessor major-version mismatch warning; track this under device qualification.
**Phase 4 touch checkpoint:** User confirms Home-pill and card-switch swipes are disabled on the P4 Clock kiosk and Clock app controls work. Earlier Quick Settings testing also found no system UI escape. P4 Personal card swipes, Home pill and Quick Settings subsequently passed user testing after a verified Personal reflash. P4 GPIO2 short and at-least-six-second presses subsequently produced no system action; touchscreen controls worked after release (user-confirmed). Other physical inputs, USB installer, detailed Personal Settings-page navigation and S3 checks remain open.
**Phase 4 LAN checkpoint:** The device answered a network reachability probe, while TCP port 80 refused the connection. The local HTTP control panel was not listening during this check.
**Firmware state:** Experimental selector, one-app composition, and initial shell/control guards exist. Physical interaction, restricted recovery, maintenance security, and release qualification remain incomplete; do not deploy a Kiosk image.

## Architecture direction

Keep shared hardware, display, storage, network, and app lifecycle services mode-neutral where possible. Put mode policy at build composition, startup selection, shell input/navigation, and control-plane boundaries. Apps should not need mode checks for routine lifecycle behavior; the system decides which apps can exist and which app may be foreground.

The kiosk allowlist must be a firmware-owned mapping from a stable app ID to a compiled factory. Do not use a free-form package ID from Kconfig or NVS to load arbitrary packages as the privileged kiosk target. Keep any build configuration typed and validated before it affects startup.

Settings used by a customer (for example, Wi-Fi provisioning) must be specified per deployment and threat model. Kiosk devices should not expose a general Settings overlay merely because it is convenient for recovery. Service-only operations belong behind an explicit maintenance procedure with physical and cryptographic controls appropriate to deployment.

## Out of scope until requirements are approved

- A payment terminal, ATM, or other regulated financial security claim.
- Runtime conversion between Personal and Kiosk modes.
- A generic web unlock flow, default PIN, hidden service gesture, or role hierarchy.
- Multi-app kiosk rotations, remote fleet administration, and customer-visible app installation.
- A production secure-boot / flash-encryption claim before keys, manufacturing flow, and recovery ownership are defined.


---

## Restored original reference (v0.17.0)

> **Historical reference:** The content below is restored verbatim from the `v0.17.0` release so the original material remains available. It predates the phased implementation and is not evidence that the described APIs, security controls, or behavior existed in the firmware. Check the current phase tracker above and the source tree before using any sample.

# Crystal OS Dual-Mode System Architecture

**Author:** Crystal OS Team
**Created:** 2025-01-23
**Status:** Design Document

## 1. Overview

Crystal OS supports two deployment modes built from a single codebase:

1. **Personal Mode** — Multi-app launcher platform for individual users
2. **Kiosk Mode** — Single-app appliance for equipment control and public-facing devices

Both modes share the same OS core (HAL, shell lifecycle, system services, Settings overlay) but differ in startup behavior, navigation rules, and compiled app set. This document describes the system-level changes required to support both modes.

---

## 2. Design Principles

### 2.1 Shared OS Core

The following components are **identical across both modes:**

- **crystal_hal** — Hardware abstraction (display, touch, buttons, GPIO, WiFi, NVS, HTTP, time)
- **crystal_shell** — App lifecycle management (onCreate/onPause/onResume/onDestroy, app switching)
- **crystal_ui** — LVGL widget helpers and resource management
- **crystal_app** — Base class and ABI for all apps (native and Lua)
- **System services** — NTP, network manager, button event dispatcher
- **Settings overlay** — WiFi configuration, network diagnostics, system info, display settings

### 2.2 Mode-Specific Differences

| Aspect | Personal Mode | Kiosk Mode |
|--------|---------------|------------|
| **Startup** | Boot into Launcher | Boot directly into specified app |
| **Apps compiled** | Launcher + multiple apps | Single target app only |
| **Home gesture** | Returns to Launcher | Disabled or app-internal navigation |
| **Back gesture** | Pops app stack / returns to Launcher | Handled by app (e.g., subpage navigation) |
| **Settings content** | Full menu (Apps, Language, Gestures, Developer) | Essential only (WiFi, Network, System, Display) |
| **Admin features** | Always accessible | Locked behind hybrid authentication |
| **App switching** | User-driven via Launcher | Not available |
| **NVS install flags** | Control app visibility in Launcher | Ignored (single app always runs) |

### 2.3 Configuration Strategy

**Build-time selection (Kconfig)** determines mode and app set.
**Runtime behavior** adapts based on compiled configuration.
**No runtime mode switching** — a device is either Personal or Kiosk, determined at flash time.

---

## 3. Build Configuration (Kconfig)

### 3.1 Mode Selection

**File:** `main/Kconfig` or `Kconfig.projbuild`

```kconfig
menu "Crystal OS Deployment"

choice CRYSTAL_DEPLOYMENT_MODE
    bool "Deployment mode"
    default CRYSTAL_MODE_PERSONAL
    help
        Select deployment mode for this firmware build.

        Personal Mode: Multi-app launcher platform for individual users.
        Kiosk Mode: Single-app appliance for equipment control.

config CRYSTAL_MODE_PERSONAL
    bool "Personal mode (multi-app launcher)"

config CRYSTAL_MODE_KIOSK
    bool "Kiosk mode (single-app appliance)"

endchoice

config CRYSTAL_KIOSK_APP
    string "Kiosk app package ID"
    depends on CRYSTAL_MODE_KIOSK
    default "card_reader"
    help
        Package ID of the app to boot in kiosk mode.
        This app will start immediately after system initialization.

config CRYSTAL_KIOSK_DISABLE_HOME
    bool "Disable Home gesture in kiosk mode"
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

### 3.2 Conditional App Compilation

**File:** `main/CMakeLists.txt`

```cmake
# Always include core components
set(CRYSTAL_CORE_COMPONENTS
    crystal_hal
    crystal_shell
    crystal_ui
    crystal_app
    crystal_settings
)

# Conditional app components
if(CONFIG_CRYSTAL_MODE_PERSONAL)
    list(APPEND app_components
        crystal_launcher
        crystal_bus_lite
        crystal_p4_resources
        # ... other apps
    )
elseif(CONFIG_CRYSTAL_MODE_KIOSK)
    # Include only the kiosk target app
    if(CONFIG_CRYSTAL_KIOSK_APP STREQUAL "card_reader")
        list(APPEND app_components crystal_card_reader)
    endif()
    # Add more kiosk apps as needed
endif()

idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "."
    REQUIRES ${CRYSTAL_CORE_COMPONENTS} ${app_components}
)
```

---

## 4. System Component Changes

### 4.1 crystal_shell Modifications

**File:** `components/crystal_shell/src/crystal_shell.cpp`

#### 4.1.1 Startup Behavior

```cpp
bool CrystalShell::initialize() {
    // Common initialization: HAL, services, Settings overlay
    if (!initializeHAL()) return false;
    if (!initializeServices()) return false;
    registerSettingsOverlay();

#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    return bootKioskMode();
#else
    return bootLauncher();
#endif
}

#ifdef CONFIG_CRYSTAL_MODE_KIOSK
bool CrystalShell::bootKioskMode() {
    const char *app_id = CONFIG_CRYSTAL_KIOSK_APP;
    CrystalPackageManifest manifest;

    if (!findAppManifest(app_id, &manifest)) {
        ESP_LOGE(TAG, "Kiosk app not found: %s", app_id);
        showFatalError("Kiosk app missing");
        return false;
    }

    CrystalApp *app = createApp(manifest);
    if (!app || !app->onCreate()) {
        ESP_LOGE(TAG, "Kiosk app failed to start: %s", app_id);
        showFatalError("Kiosk app failed");
        return false;
    }

    kiosk_app_ = app;
    current_app_ = app;
    ESP_LOGI(TAG, "Kiosk mode: running %s", app_id);
    return true;
}
#endif

bool CrystalShell::bootLauncher() {
    // Existing launcher startup logic
    // ...
}
```

#### 4.1.2 Gesture Handling

```cpp
void CrystalShell::onHomeGesture() {
#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    #ifdef CONFIG_CRYSTAL_KIOSK_DISABLE_HOME
        // Home gesture completely disabled
        return;
    #else
        // Forward Home as Back to the app
        if (current_app_) {
            current_app_->onBack();
        }
    #endif
#else
    // Normal behavior: return to launcher
    if (current_app_ != launcher_) {
        switchToLauncher();
    }
#endif
}

void CrystalShell::onBackGesture() {
#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    // In kiosk mode, Back is always app-internal
    if (current_app_) {
        current_app_->onBack();
    }
#else
    // Normal behavior: app handles first, then shell
    if (current_app_ && !current_app_->onBack()) {
        switchToLauncher();
    }
#endif
}
```

#### 4.1.3 App Lifecycle in Kiosk Mode

```cpp
void CrystalShell::handleAppCrash(CrystalApp *app) {
#ifdef CONFIG_CRYSTAL_MODE_KIOSK
    // In kiosk mode, restart the app immediately
    ESP_LOGE(TAG, "Kiosk app crashed, restarting...");
    app->onDestroy();

    // Brief delay to avoid tight crash loop
    vTaskDelay(pdMS_TO_TICKS(1000));

    if (!app->onCreate()) {
        ESP_LOGE(TAG, "Kiosk app restart failed, entering safe mode");
        showFatalError("Kiosk app failed to restart");
    }
#else
    // Normal behavior: return to launcher
    switchToLauncher();
#endif
}
```

### 4.2 Settings Overlay Modifications

**File:** `components/crystal_settings/src/crystal_settings.cpp`

#### 4.2.1 Panel Registration

```cpp
void CrystalSettings::populatePanels() {
    // Essential panels (always present)
    addPanel("WiFi", createWiFiPanel);
    addPanel("Network", createNetworkPanel);
    addPanel("System", createSystemPanel);
    addPanel("Display", createDisplayPanel);

#ifndef CONFIG_CRYSTAL_MODE_KIOSK
    // Personal mode: full menu
    addPanel("Apps", createAppsPanel);
    addPanel("Language", createLanguagePanel);
    addPanel("Gestures", createGesturesPanel);
    addPanel("Developer", createDeveloperPanel);
#else
    // Kiosk mode: admin-locked panels
    #ifndef CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK
        // If admin lock disabled, show all panels
        addPanel("Advanced", createAdvancedPanel);
    #else
        // Admin lock enabled: show unlock button
        addPanel("Admin", createAdminUnlockPanel);
    #endif
#endif
}
```

#### 4.2.2 Admin Authentication

```cpp
#ifdef CONFIG_CRYSTAL_SETTINGS_ADMIN_LOCK

class AdminAuth {
public:
    enum class UnlockMethod {
        None,
        PIN,          // On-device PIN entry
        WebToken,     // Temporary token from web portal
    };

    bool isUnlocked() const { return unlocked_; }

    bool unlockWithPIN(const char *pin) {
        char stored_pin[16];
        if (!readPINFromNVS(stored_pin, sizeof(stored_pin))) {
            return false;
        }
        if (strcmp(pin, stored_pin) == 0) {
            unlocked_ = true;
            startInactivityTimer();
            return true;
        }
        return false;
    }

    bool unlockWithWebToken(const char *token) {
        // Web portal sets temporary token in NVS
        char stored_token[64];
        if (!readWebTokenFromNVS(stored_token, sizeof(stored_token))) {
            return false;
        }
        if (strcmp(token, stored_token) == 0) {
            unlocked_ = true;
            clearWebTokenFromNVS();
            startInactivityTimer();
            return true;
        }
        return false;
    }

    void lock() {
        unlocked_ = false;
        stopInactivityTimer();
    }

private:
    bool unlocked_ = false;
    lv_timer_t *inactivity_timer_ = nullptr;
    static constexpr uint32_t kInactivityTimeout = 300000; // 5 minutes

    void startInactivityTimer() {
        if (inactivity_timer_) lv_timer_del(inactivity_timer_);
        inactivity_timer_ = lv_timer_create([](lv_timer_t *t) {
            auto *auth = static_cast<AdminAuth*>(t->user_data);
            auth->lock();
        }, kInactivityTimeout, this);
        lv_timer_set_repeat_count(inactivity_timer_, 1);
    }

    void stopInactivityTimer() {
        if (inactivity_timer_) {
            lv_timer_del(inactivity_timer_);
            inactivity_timer_ = nullptr;
        }
    }
};

#endif
```

### 4.3 App Registration

**File:** `main/main.cpp`

```cpp
void registerApps(CrystalShell &shell) {
#ifdef CONFIG_CRYSTAL_MODE_PERSONAL
    // Register all apps for launcher
    shell.registerApp("launcher", createLauncher);
    shell.registerApp("bus_lite", createBusLite);
    shell.registerApp("p4_resources", createP4Resources);
    // ... other apps
#elif CONFIG_CRYSTAL_MODE_KIOSK
    // Register only the kiosk app
    const char *app_id = CONFIG_CRYSTAL_KIOSK_APP;
    if (strcmp(app_id, "card_reader") == 0) {
        shell.registerApp(app_id, createCardReader);
    }
    // Add more kiosk apps as needed
#endif
}
```

---

## 5. Hybrid Admin Authentication

### 5.1 Authentication Flow

```mermaid
flowchart TD
    START[Settings opened] --> CHECK{Kiosk mode?}
    CHECK -->|No| FULL[Show full menu]
    CHECK -->|Yes| ESSENTIAL[Show essential panels only]
    ESSENTIAL --> ADMIN_BTN[Admin button at bottom]
    ADMIN_BTN --> METHOD{Unlock method?}
    METHOD -->|PIN| PIN_ENTRY[Enter PIN on device]
    METHOD -->|Web| WEB_LOGIN[Login via web portal]
    PIN_ENTRY --> VALID_PIN{PIN correct?}
    VALID_PIN -->|Yes| UNLOCK[Unlock advanced panels]
    VALID_PIN -->|No| DENY[Show error, retry]
    WEB_LOGIN --> TOKEN[Portal sets unlock token in NVS]
    TOKEN --> UNLOCK
    UNLOCK --> TIMER[Start 5-minute inactivity timer]
    TIMER --> TIMEOUT{Timer expires or Settings closed?}
    TIMEOUT --> LOCK[Lock advanced panels]
```

### 5.2 PIN Management

**Storage:** NVS partition, namespace `crystal_admin`

```cpp
// Key: "admin_pin"
// Value: SHA-256 hash of PIN (not plaintext)
// Factory default: hash of "000000"

bool AdminAuth::setPIN(const char *new_pin) {
    if (!new_pin || strlen(new_pin) < 4 || strlen(new_pin) > 16) {
        return false;
    }

    uint8_t hash[32];
    mbedtls_sha256((const unsigned char*)new_pin, strlen(new_pin), hash, 0);

    nvs_handle_t handle;
    if (nvs_open("crystal_admin", NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }

    esp_err_t err = nvs_set_blob(handle, "admin_pin", hash, sizeof(hash));
    nvs_commit(handle);
    nvs_close(handle);

    return err == ESP_OK;
}
```

### 5.3 Web Token Flow

1. Admin logs into web portal with password
2. Portal UI has "Unlock Device Settings" button
3. Click generates random 32-byte token, stores in NVS `crystal_admin::web_token` with 5-minute TTL
4. Portal shows 6-digit code derived from token (e.g., first 6 hex chars)
5. Admin opens Settings on device, taps "Admin", enters code
6. Device hashes code, compares with NVS token
7. Match unlocks, clears token from NVS

---

## 6. Network Services

### 6.1 Services in Both Modes

| Service | Personal Mode | Kiosk Mode |
|---------|---------------|------------|
| **WiFi Station** | ✅ | ✅ |
| **NTP Client** | ✅ | ✅ |
| **HTTP Client** | ✅ | ✅ |
| **mDNS** | ✅ Optional | ✅ Optional |
| **Web Portal (HTTPS server)** | ❌ | ✅ (card reader) |
| **SFTP Client** | ❌ | ✅ (card reader) |

### 6.2 Web Portal in Kiosk Mode

The card reader app includes an embedded HTTPS server for admin configuration. This is **app-specific**, not a system service.

**Integration points:**
- App calls `crystal_hal::getNetworkStatus()` to check connectivity
- App registers its own HTTP server using ESP-IDF `esp_http_server`
- Settings overlay shows portal status in System panel (IP address, port)
- Portal shares admin authentication with Settings (same PIN/password)

---

## 7. Memory and Flash Layout

### 7.1 Flash Partitioning

**Partition table must accommodate both modes:**

```
# name,     type, subtype, offset,  size,    flags
nvs,        data, nvs,     0x9000,  0x6000,
phy_init,   data, phy,     0xf000,  0x1000,
factory,    app,  factory, 0x10000, 3M,
storage,    data, fat,     ,        512K,
coredump,   data, coredump,,        64K,
```

**Flash usage estimates:**

| Mode | Firmware Size | Available for App Code |
|------|---------------|------------------------|
| Personal Mode | ~2.2 MB | ~800 KB for all apps |
| Kiosk Mode | ~1.5 MB | ~1.5 MB for single app |

Kiosk mode saves flash by excluding Launcher, unused apps, and Lua runtime (if not needed).

### 7.2 DRAM Budget

**Shared baseline:** ~200 KB (HAL, shell, LVGL, WiFi stack)

| Mode | Additional DRAM | Total | Available for App |
|------|----------------|-------|-------------------|
| Personal | +80 KB (Launcher + app registry) | ~280 KB | ~240 KB |
| Kiosk | +20 KB (single app registration) | ~220 KB | ~300 KB |

Kiosk mode has more DRAM headroom because only one app is ever loaded.

---

## 8. Build Targets and Recipes

### 8.1 Recommended sdkconfig Profiles

**Personal Mode:**
```bash
idf.py set-target esp32s3
idf.py menuconfig
# Select: Crystal OS Deployment → Personal mode
# Enable: Bus Lite, P4 Resources, Lua Runtime
idf.py build
idf.py -p /dev/ttyUSB0 flash
```

**Kiosk Mode (Card Reader):**
```bash
idf.py set-target esp32s3
idf.py menuconfig
# Select: Crystal OS Deployment → Kiosk mode
# Set: Kiosk app package ID → "card_reader"
# Enable: Disable Home gesture
# Enable: Lock advanced settings
idf.py build
idf.py -p /dev/ttyUSB0 flash
```

### 8.2 Factory Configuration Files

Store mode-specific configurations:

```
sdkconfig.personal     → Personal mode defaults
sdkconfig.kiosk        → Kiosk mode defaults
sdkconfig.cardreader   → Card reader kiosk variant
```

**Usage:**
```bash
cp sdkconfig.cardreader sdkconfig
idf.py build
```

---

## 9. Testing Strategy

### 9.1 Mode-Specific Test Suites

**Personal Mode Tests:**
- Launcher boots and shows all installed apps
- App switching via gesture and Home button
- Settings shows full menu
- NVS install flags control app visibility

**Kiosk Mode Tests:**
- Target app boots immediately
- Home gesture disabled (or forwarded as Back)
- Settings shows essential panels only
- Admin unlock grants access to advanced panels
- App crash triggers restart, not launcher fallback

### 9.2 Shared Tests

Both modes must pass:
- WiFi connection and reconnection
- NTP synchronization
- Settings overlay opens/closes without crashing active app
- Display brightness changes apply immediately
- Network diagnostics show correct status

### 9.3 Transition Testing

**NOT SUPPORTED:** Runtime mode switching.
Once flashed, a device stays in its mode until reflashed.
No test needed for Personal → Kiosk or vice versa without reflashing.

---

## 10. Migration Path

### 10.1 Existing Personal Mode Devices

No action required. Personal mode remains default.

### 10.2 New Kiosk Deployments

1. Create kiosk app (e.g., Card Reader)
2. Configure `sdkconfig.cardreader` with kiosk mode enabled
3. Flash firmware with kiosk configuration
4. Device boots directly into app
5. Admin configures via web portal or on-device PIN

### 10.3 Development Workflow

Developers can build both modes from the same repository:

```bash
# Build personal mode for testing new apps
cp sdkconfig.personal sdkconfig
idf.py build flash monitor

# Build kiosk mode for card reader testing
cp sdkconfig.cardreader sdkconfig
idf.py build flash monitor
```

No code changes needed between builds (only Kconfig).

---

## 11. Security Considerations

### 11.1 Kiosk Mode Lockdown

**Physical security:**
- Home button cannot escape app (when disabled)
- Settings overlay accessible but limited to diagnostics
- Advanced settings require PIN or web authentication

**Software security:**
- Admin PIN stored as SHA-256 hash, not plaintext
- Web tokens expire after 5 minutes
- Failed PIN attempts logged (future: lockout after N attempts)

### 11.2 Network Security

**Card reader kiosk mode:**
- SFTP uses SSH host key verification (no TOFU)
- Web portal uses TLS (self-signed cert acceptable for local admin)
- NTP uses stdtime.gov.hk (HK government NTP server)

**Personal mode:**
- Apps use HTTP client only (no server)
- WiFi credentials stored in encrypted NVS

---

## 12. Future Extensions

### 12.1 Multiple Kiosk Apps

Support multiple kiosk app IDs:
```kconfig
config CRYSTAL_KIOSK_APP
    string "Kiosk app package ID"
    default "card_reader"
    # Extend to: "card_reader", "vending_machine", "info_kiosk"
```

### 12.2 Remote Management

Kiosk devices could phone home for:
- OTA firmware updates
- Configuration sync
- Usage telemetry
- Remote diagnostics

### 12.3 Dynamic Admin Unlock

Web portal could:
- Temporarily enable developer options
- Trigger device reboot
- Fetch logs via HTTP API

---

## 13. Summary

**Single codebase, two deployment modes:**

| Component | Shared | Personal-Only | Kiosk-Only |
|-----------|--------|---------------|------------|
| HAL, Shell, UI, Services | ✅ | | |
| Settings (WiFi, Network, System) | ✅ | | |
| Settings (Apps, Language) | | ✅ | |
| Settings (Admin lock) | | | ✅ |
| Launcher app | | ✅ | |
| Multiple apps | | ✅ | |
| Single app boot | | | ✅ |
| Home gesture to launcher | | ✅ | |
| Home gesture disabled/repurposed | | | ✅ |
| Web portal (app-specific) | | | ✅ (card reader) |

**Key advantages:**
- 95% code reuse between modes
- Same app lifecycle for all apps
- Build-time configuration via Kconfig
- No runtime mode switching complexity
- Appropriate security for each use case

**Implementation effort:**
- Kconfig changes: ~50 lines
- crystal_shell modifications: ~200 lines
- crystal_settings modifications: ~150 lines
- Admin authentication: ~300 lines
- Total system changes: ~700 lines

The card reader app itself is separate work (see CARD_READER_DEVELOPMENT_PLAN.md).

---

**Next Steps:**
1. Review and approve this architecture
2. Implement kiosk mode in crystal_shell (Phase 1)
3. Implement admin authentication in crystal_settings (Phase 2)
4. Develop card reader app (parallel track, see development plan)
5. Integration testing with both modes
