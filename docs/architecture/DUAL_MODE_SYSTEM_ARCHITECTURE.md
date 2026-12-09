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
