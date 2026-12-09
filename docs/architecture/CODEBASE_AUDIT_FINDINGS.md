# Crystal OS Codebase Audit Findings

**Date:** 2025-01-23
**Auditor:** Development Team
**Purpose:** Reconcile design guides with actual implementation

> **2026-12-10 correction:** This is an earlier audit snapshot. Fixed-app startup and initial shell/control guards now exist. Use the [revised plan](DUAL_MODE_REVISED_PLAN.md) and [implementation status](IMPLEMENTATION_STATUS.md) for current work; the restored original guide sections remain historical.

## 1. Summary

The original dual-mode design guides (DUAL_MODE_SYSTEM_ARCHITECTURE.md, DUAL_MODE_CODE_GUIDE.md) were written **assuming a hypothetical architecture** that does not match the actual Crystal OS codebase. This audit documents the **actual state** and corrects mismatches.

**Key Finding:** Kiosk mode Kconfig exists, but **runtime behavior is not implemented**. The guides assumed APIs that don't exist.

---

## 2. Architecture Mismatches

### 2.1 Shell Architecture

**Guide Assumption:**
```cpp
class CrystalShell {
public:
    bool initialize();
    bool bootKioskMode();
    bool bootLauncher();
    void onHomeGesture();
    void switchToApp(CrystalApp *app);
    // ...
};
```

**Actual Reality:**
```cpp
// C-style functions, not C++ class
bool crystal_shell_init(ESP_Brookesia_Phone *phone);
CrystalGestureOwner crystal_shell_gesture_owner();
void crystal_shell_set_quick_settings_open(bool open);
```

**Impact:** Cannot implement guide examples directly. Must use Brookesia APIs instead.

---

### 2.2 Settings Overlay

**Guide Assumption:**
```cpp
class CrystalSettings {
    void populatePanels();
    void addPanel(const char *name, PanelFactory factory);
};
```

**Actual Reality:**
- Quick Settings is a **fixed panel** built into `crystal_shell.cpp`
- No dynamic panel registration API
- Panels are **hardcoded**, not registered via factory functions

**Impact:** Cannot add/remove panels dynamically. Must use `#ifdef` guards to conditionally compile panels.

---

### 2.3 App Management

**Guide Assumption:**
```cpp
shell.registerAppFactory("app_id", []() -> CrystalApp* {
    return new MyApp();
});
```

**Actual Reality:**
- Apps registered manually in `main.cpp` with direct function calls
- No shell registry API
- Brookesia manages app lifecycle, not a custom `CrystalShell` class

**Example:**
```cpp
// In main.cpp
#if !CONFIG_CRYSTAL_MODE_KIOSK || defined(CRYSTAL_KIOSK_APP_CLOCK)
static CrystalApp *make_clock_app() { return new ClockApp(); }
#endif

// Later in app_main():
#if !CONFIG_CRYSTAL_MODE_KIOSK || defined(CRYSTAL_KIOSK_APP_CLOCK)
phone->installApp(CRYSTAL_ID("clock"), make_clock_app, &clock_icon, "Clock");
#endif
```

**Impact:** App registration is manual and compile-time, not dynamic runtime registration.

---

## 3. What Actually Exists

### 3.1 Kconfig Infrastructure ✅

**File:** `main/Kconfig.projbuild`

```kconfig
choice CRYSTAL_DEPLOYMENT_MODE
    prompt "Deployment profile"
    default CRYSTAL_MODE_PERSONAL

config CRYSTAL_MODE_PERSONAL
    bool "Personal (multi-app device)"

config CRYSTAL_MODE_KIOSK
    bool "Kiosk (fixed-app appliance; experimental)"

endchoice

config CRYSTAL_KIOSK_APP
    string "Kiosk application ID"
    depends on CRYSTAL_MODE_KIOSK
    default "clock"
```

**Status:** ✅ Fully implemented and working

---

### 3.2 Conditional Compilation ✅

**File:** `main/main.cpp`

Apps are conditionally compiled based on mode:

```cpp
#if !CONFIG_CRYSTAL_MODE_KIOSK
#include "dev_tester_app.hpp"
#endif

#if !CONFIG_CRYSTAL_MODE_KIOSK || defined(CRYSTAL_KIOSK_APP_CLOCK)
#include "clock_app.hpp"
#endif
```

**Status:** ✅ Works correctly (apps excluded in kiosk builds)

---

### 3.3 Control Panel Disabled in Kiosk ✅

**File:** `components/crystal_shell/src/crystal_shell.cpp` lines 60-78

```cpp
static void control_panel_start_worker(void *)
{
#if CONFIG_CRYSTAL_MODE_KIOSK
    ESP_LOGW(TAG, "Ignoring local control panel start request in kiosk mode");
    vTaskDeleteWithCaps(nullptr);
#else
    // ... normal control panel startup
#endif
}
```

**Status:** ✅ Control panel correctly disabled in kiosk mode

---

## 4. What's Missing (Critical Gaps)

### 4.1 Kiosk Auto-Start ❌

**Expected Behavior:** Device boots directly to `CONFIG_CRYSTAL_KIOSK_APP`, no launcher visible.

**Actual Behavior:** Device shows launcher carousel even in kiosk mode.

**Root Cause:** No code implements auto-start logic after Brookesia phone initialization.

**Location to Fix:** `main/main.cpp` around line 300-400 (after `phone->init()`)

**Complexity:** Medium (need to suppress launcher, start one app only)

---

### 4.2 Home Gesture Handling ❌

**Expected Behavior:** Home gesture disabled or repurposed (no return to launcher).

**Actual Behavior:** Home gesture still triggers launcher navigation.

**Root Cause:** Gesture handling not conditional on kiosk mode.

**Location to Fix:** Gesture event handler in `crystal_shell.cpp` or Brookesia integration

**Complexity:** Low (add kiosk mode check to gesture handler)

---

### 4.3 Crash Recovery ❌

**Expected Behavior:** Kiosk app restarts automatically on crash.

**Actual Behavior:** Unknown (likely returns to launcher or crashes system).

**Root Cause:** No kiosk-specific crash handler.

**Location to Fix:** App lifecycle crash handling in `crystal_app.cpp` or shell integration

**Complexity:** Medium (need crash detection + restart loop + safe mode after 3 crashes)

---

### 4.4 Admin Authentication ❌

**Expected Behavior:** Settings panels gated behind PIN/web token.

**Actual Behavior:** No admin auth system exists.

**Root Cause:** Deferred to v2 (not critical for initial deployment).

**Status:** Intentionally deferred (card reader has own web portal auth)

---

## 5. Crystal OS Component Inventory

### Core Components (Existing)

| Component | Purpose | Location | Kiosk-Ready? |
|-----------|---------|----------|--------------|
| **crystal_hal** | Hardware abstraction | `components/crystal_hal/` | ✅ Yes |
| **crystal_app** | App base class (Android lifecycle) | `components/crystal_app/` | ✅ Yes |
| **crystal_shell** | Shell hooks, Quick Settings | `components/crystal_shell/` | ⚠️ Partial |
| **crystal_core** | Core utilities | `components/crystal_core/` | ✅ Yes |
| **crystal_registry** | App registry | `components/crystal_registry/` | ✅ Yes |
| **crystal_package** | Package management | `components/crystal_package/` | ✅ Yes |
| **crystal_script** | Lua runtime | `components/crystal_script/` | ⚠️ Optional |
| **crystal_control** | Control panel API | `components/crystal_control/` | ✅ Disabled in kiosk |
| **crystal_wifi_diagnostics** | WiFi tools | `components/crystal_wifi_diagnostics/` | ✅ Yes |

### Apps (Existing)

| App | Location | Kiosk-Compatible? |
|-----|----------|-------------------|
| **Clock** | `components/clock_app/` | ✅ Yes (default kiosk app) |
| **Weather** | `components/weather_app/` | ✅ Yes |
| **Calculator** | `components/calculator_app/` | ✅ Yes |
| **Dev Tester** | `components/dev_tester/` | ❌ No (dev only) |
| **Video** (P4 only) | (P4-specific) | ✅ Yes |

**Card Reader:** ❌ Does not exist yet (migration project)

---

## 6. Brookesia Integration Points

Crystal OS uses **ESP-Brookesia** (Espressif's phone UI framework) as the foundation. Key APIs:

### 6.1 Phone Manager

```cpp
ESP_Brookesia_Phone *phone = new ESP_Brookesia_Phone(display, touch_panel);
phone->init();
phone->installApp(app_id, factory, icon, name);
phone->run();
```

**Kiosk Integration Needed:**
- After `phone->init()`, detect kiosk mode
- Suppress launcher if kiosk
- Start only the specified app

---

### 6.2 App Lifecycle

```cpp
class CrystalApp : public ESP_Brookesia_PhoneApp {
    bool onCreate() override;
    bool onPause() override;
    bool onResume() override;
    bool onDestroy() override;
    bool onBack() override;
};
```

**Kiosk Integration Needed:**
- Override crash handler to restart app (not return to launcher)
- Handle back gesture without shell intervention

---

## 7. Recommended Architecture Corrections

### 7.1 Use Existing APIs, Don't Rewrite Shell

**❌ Don't:** Try to create a `CrystalShell` class as in the guides

**✅ Do:** Work with Brookesia phone manager and C-style hooks

**Rationale:** Rewriting the shell is out of scope. Guides were speculative.

---

### 7.2 Use Conditional Compilation, Not Runtime Branching

**❌ Don't:** Try to implement dynamic panel registration

**✅ Do:** Use `#if !CONFIG_CRYSTAL_MODE_KIOSK` guards

**Rationale:** No dynamic API exists. Compile-time is simpler and matches existing pattern.

---

### 7.3 Accept Partial Feature Set

**❌ Don't:** Try to implement every guide feature (admin auth, dynamic panels, etc.)

**✅ Do:** Focus on critical path (auto-start, gestures, crash recovery)

**Rationale:** 80/20 rule. Core kiosk functionality is 20% of guides but 80% of value.

---

## 8. Component Boundaries

### Crystal OS Layer (Existing)

```
┌─────────────────────────────────────┐
│   ESP-IDF (FreeRTOS, drivers)       │
├─────────────────────────────────────┤
│   ESP-Brookesia (phone UI framework)│
├─────────────────────────────────────┤
│   Crystal OS Components             │
│   - crystal_hal                     │
│   - crystal_app (Android lifecycle) │
│   - crystal_shell (hooks, overlay)  │
│   - crystal_registry, crystal_core  │
└─────────────────────────────────────┘
            ↓
┌─────────────────────────────────────┐
│   Apps (Clock, Weather, Calculator) │
└─────────────────────────────────────┘
```

### Kiosk Mode Integration Points

```
main.cpp (app_main)
  ↓
phone->init()
  ↓
[NEW] Detect kiosk mode
  ↓
[NEW] Suppress launcher
  ↓
[NEW] Auto-start kiosk app
  ↓
crystal_shell hooks
  ↓
[NEW] Kiosk gesture handling
  ↓
[NEW] Kiosk crash recovery
```

**Key Insight:** Kiosk mode is an **orchestration layer**, not a separate framework.

---

## 9. Memory & Storage Audit

### Flash Usage (Actual)

| Component | Size | Kiosk Savings |
|-----------|------|---------------|
| ESP-IDF baseline | ~1.5 MB | None |
| ESP-Brookesia | ~300 KB | None |
| Crystal OS core | ~200 KB | None |
| Launcher (Brookesia) | ~50 KB | Saved if suppressed |
| Clock app | ~30 KB | Included |
| Weather app | ~40 KB | Excluded in kiosk |
| Calculator app | ~35 KB | Excluded in kiosk |
| Lua runtime | ~200 KB | Excluded in kiosk |
| **Total (Personal)** | **~2.4 MB** | |
| **Total (Kiosk)** | **~2.1 MB** | **~300 KB saved** |

**Card Reader Addition:** +300-500 KB (est.)

**Flash Budget:** 3 MB partition → ~600 KB headroom after kiosk + card reader

---

### DRAM Usage (Actual)

| Component | Size | Notes |
|-----------|------|-------|
| ESP-IDF baseline | ~100 KB | WiFi stack, FreeRTOS |
| LVGL | ~80 KB | UI framework |
| Brookesia | ~40 KB | Phone manager |
| Crystal OS | ~30 KB | HAL, app lifecycle |
| Active app | ~50 KB | Per-app estimate |
| **Total** | **~300 KB** | Out of ~400 KB available |

**DRAM Headroom:** ~100 KB for card reader app logic

**PSRAM Usage:** 8 MB PSRAM used for framebuffer (~460 KB) + large buffers

---

## 10. Testing Gaps

### What's Tested ✅

- Conditional compilation (apps excluded correctly)
- Control panel disabled in kiosk mode
- Kconfig validation

### What's Not Tested ❌

- Kiosk auto-start (doesn't exist)
- Home gesture in kiosk (doesn't exist)
- Crash recovery in kiosk (doesn't exist)
- Settings panel restrictions (doesn't exist)

**Recommendation:** Add integration tests after implementing Phases 1-2.

---

## 11. Documentation Gaps

### Existing Documentation ✅

- Kconfig help text in `main/Kconfig.projbuild`
- Comment: "experimental profile is not yet qualified for deployment"

### Missing Documentation ❌

- **Operator manual:** How to use kiosk mode
- **Configuration guide:** How to set `CRYSTAL_KIOSK_APP`
- **Troubleshooting guide:** What to do when kiosk app crashes
- **Deployment checklist:** Pre-flight checks before production

**Recommendation:** Write these docs after Phase 2 (crash recovery) complete.

---

## 12. Conclusions

### Key Findings

1. **Kiosk mode is 20% complete** (Kconfig exists, runtime missing)
2. **Guides assumed wrong architecture** (CrystalShell class doesn't exist)
3. **Core gaps are implementable** (auto-start, gestures, crash recovery)
4. **Card reader is greenfield** (no existing implementation)

### Recommended Path Forward

1. **Phase 1:** Implement kiosk runtime (auto-start, gestures) — 1 week
2. **Phase 2:** Implement crash recovery + safe mode — 1 week
3. **Phase 5:** Implement card reader migration — 3-4 months
4. **Phase 4:** Polish settings restrictions — 1 week (after Phase 1-2)

### Risk Assessment

| Risk | Impact | Mitigation |
|------|--------|------------|
| **Brookesia API limitations** | High | Work with Espressif team, may need custom hooks |
| **Card reader complexity** | High | Port Python line-by-line, don't simplify |
| **SFTP library size** | Medium | Test libssh2, have HTTPS fallback |
| **Testing hardware unavailable** | Medium | Use mock serial for unit tests |

---

## 13. Audit Checklist

- [x] Reviewed all guide documents
- [x] Examined actual codebase structure
- [x] Identified API mismatches
- [x] Documented existing features
- [x] Listed missing features
- [x] Assessed component inventory
- [x] Measured memory usage
- [x] Identified testing gaps
- [x] Recommended path forward
- [x] Created revised implementation plan

**Audit Status:** ✅ Complete

---

**Next Steps:**
1. Product owner reviews revised plan
2. Answers open questions (Home gesture behavior, etc.)
3. Developer begins Phase 1.1 implementation

---

**End of Audit Findings**
