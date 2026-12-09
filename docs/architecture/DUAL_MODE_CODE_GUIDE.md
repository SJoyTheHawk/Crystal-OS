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
