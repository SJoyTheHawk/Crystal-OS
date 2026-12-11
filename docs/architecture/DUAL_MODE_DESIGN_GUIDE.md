# Crystal OS Dual-Mode Design Guide

> **2026-12-10 device update:** P4 real failed startup, three STOP retries, three panic retries and final Clock healthy-minute checks pass. The user confirmed the restricted service screen and that Home-pill/card-switch swipes are disabled while Clock app controls work. [Evidence](../test-evidence/dual-mode/2026-12-10-p4-recovery.txt). Remaining physical board-button, Personal hardware, USB, S3, service and OTA qualification stays open.

> **Active work queue:** [Revised implementation plan](DUAL_MODE_REVISED_PLAN.md) and [status](IMPLEMENTATION_STATUS.md). This document preserves the deployment contract and earlier implementation evidence; its phase numbers differ from the revised plan.

**Status:** Design contract for the phased proposal
**Reviewed:** 2026-12-10
**Implementation status:** Phases 1–2 complete; P4 fixed-app boot and restricted failed-start rendering pass; stop/panic retry limits verified. Physical input, native USB, S3 and OTA qualification remain open.

The phase status and repository baseline live in [DUAL_MODE_SYSTEM_ARCHITECTURE.md](DUAL_MODE_SYSTEM_ARCHITECTURE.md). This guide describes what a user or service technician may do in each deployment mode. It is a set of requirements for later implementation, not evidence that those controls already exist.

## Personal mode

Personal mode preserves the current device behavior: users can choose among enabled apps, move between apps with supported gestures, and use the system pages and app-management functions intended for a personal device. It remains the default build profile. Phase 2 must verify that the default profile does not silently change this behavior.

## Kiosk mode

Kiosk mode is an appliance interaction model. On startup, the device enters its configured, firmware-approved app. During normal use, the customer stays in that app. There is no launcher, app carousel, app installation, general developer UI, or ordinary-user path to system administration.

```mermaid
flowchart TD
    B[Power on] --> V[Verify firmware and kiosk target]
    V -->|valid| A[Start fixed kiosk app]
    V -->|invalid| R[Restricted recovery state]
    A --> U[Customer uses kiosk app]
    U -->|app internal navigation| A
    U -->|system / home / app switch input| A
    A -->|authorized service procedure| M[Maintenance state]
    M -->|resume or reboot| V
    A -->|repeated app failure| R
```

The restricted recovery state must not expose the Personal launcher. Its screen and available actions must be designed in Phase 6 so that a failed target can be repaired without leaving a public customer with general system control.

## Control and service boundary

Treat all customer-accessible touch, buttons, network traffic, package storage, and reboot behavior as untrusted input. A kiosk policy must cover more than the Home gesture:

- Do not create launcher or app-switch controls in kiosk mode. Block their input paths too; hiding a visual affordance alone is insufficient.
- Do not expose Settings, app enable/order management, package installation/removal, developer tools, logs, pairing, or reboot controls in the customer surface.
- The current local management API and USB package-install transport are part of the system attack surface. Kiosk builds must disable or gate them by an explicit service policy.
- Do not rely on a default PIN, a hidden touch sequence, a bearer code shown on an unsecured web page, or an open local web portal as admin authentication. A customer-visible "Admin access" control guarded by a properly provisioned PIN (no default) is the approved 2026-12-11 exception to "keep service details out of the customer UI"; it is limited to the Quick Settings panel and opens only the kiosk-restricted settings page.
- Do not let NVS app enable/order state override the fixed kiosk target.
- Do not automatically fall back to the Personal launcher if the target app is missing or crashes.
- Do not treat signed packages alone as authorization for the kiosk target. The target must be selected from the firmware's approved factory map.

The service-entry method remains a Phase 5 design decision. Candidate controls must be assessed against physical access, network exposure, credential provisioning, key storage, audit needs, factory reset, and field recovery. Keep service details out of the customer UI unless a deployment requirement explicitly calls for a customer-operated function.

## Customer operation requirements

Before Phase 3 design is accepted, the selected kiosk application must define:

1. Which navigation belongs inside the app, including a deliberate Back action if needed.
2. Whether customers can change network or display configuration. If needed, each allowed action must be narrow and must not open a general Settings route.
3. What the display says during startup, temporary network loss, app restart, and restricted recovery.
4. Whether physical buttons are app controls, disabled controls, or service-only inputs.
5. Accessibility, language, idle timeout, privacy, and data-clearing behavior for the specific deployment.

If these requirements are not supplied by the kiosk-app owner, use the conservative rule: no customer-accessible system controls and no customer data retained across transactions beyond what the app explicitly needs.

## Kiosk Quick Settings and administrator access (agreed target, 2026-12-11)

This section defines the approved kiosk configuration surface. It is a design
contract for implementation. Phase 4a now implements the panel and admin
session; host/build checks pass and the P4 UI was user-accepted on 2026-12-12.
Remaining security and device qualification checks are recorded in the plan.
Personal mode keeps its existing unrestricted Quick Settings and Settings behavior.

**2026-12-12 intermediate checkpoint:** The user requested replacing the narrow
administrator Settings page with Personal mode's existing options first, then
stopping before plan-specific option changes. The implementation shares the
Personal option builder and page callbacks behind the existing PIN/session
entry. The subsequent refinement retains these shared pages, hiding only Manage Apps
and Developer Tools in kiosk mode. Quick Settings cannot open while any
Settings page is open. See the
[override handoff](../test-evidence/dual-mode/2026-12-12-personal-settings-override.md).

### Agreed behavior (user-confirmed target)

1. Kiosk Quick Settings exposes brightness and volume publicly.
2. Wi-Fi and other permitted configuration require administrator PIN
   authentication.
3. Before authentication, the access control reads "Admin access".
4. PIN entry shows "Enter administrator PIN", with masked digits.
5. After authentication, the same control becomes "Sign out", in the same
   position.
6. A persistent "Admin mode — sign out when finished" banner indicates
   elevated access.
7. Signing out or reaching the inactivity timeout closes protected settings,
   clears administrator access and restores the locked UI.
8. App switching, app management, developer tools and other kiosk escape
   paths remain blocked, including during administrator access.
9. The locked panel stays compact, with protected controls hidden. After
   authentication it expands using Personal mode's existing icon-only small
   buttons and Wi-Fi icon/SSID/status rendering. The Sign out tile replaces
   Admin access; it is not a separate tile.
10. The sixth PIN digit submits automatically; the checkmark button remains.
    Attempts remaining appear only after a failed PIN. The close button or a
    direct click outside the dialog dismisses it.

### Resolved implementation parameters (user-confirmed, 2026-12-11)

These parameters are agreed requirements for the Phase 4a increment.

**Initial provisioning.** No shared or default PIN. On first boot with no PIN
hash in NVS, the device logs a one-time setup token to the serial console
only — never on screen. The operator uses the one-time token with the serial
command `admin provision <token> <new PIN> <repeat PIN>`. The new PIN must
be entered twice. After the hash is stored, the token is invalidated
and never emitted again. A first-arriving public user cannot claim the device
because the token is only visible on the console and is single-use. Rationale:
the deployment contract forbids default PINs, there is no web portal to
mediate a claim, and the serial console is already the operator's channel.

**PIN policy.** Exactly 6 digits. Stored as PBKDF2-HMAC-SHA256 (10,000
iterations) with a 16-byte random salt in NVS namespace `crystal_admin`; no
plaintext or bare SHA-256. Change-PIN flow requires the current PIN, then
the new PIN twice. Attempt throttling: 5 consecutive wrong attempts lock
entry for 60 seconds; the lockout is RAM-only (a reboot clears it — the
lockout deters casual guessing, not a determined physical attacker; that
threat is out of scope without flash encryption and secure boot).

**Forgotten-PIN recovery.** A serial-console reset token is the recovery
path. On a device with the reader PCB's GPIO2 service button, holding it at
cold power-on emits the single-use reset token when the
`CRYSTAL_ADMIN_RESET_GPIO2` Kconfig option is enabled; on other designs the
operator runs `admin reset` from the serial console. Nothing appears on the public
screen. GPIO2 must never be assumed present: it belongs to the smartcard
reader PCB, not to every deployment. The historical web-token recovery flow
is removed — there is no web portal in this project.

**Session and inactivity timeout.** 3 minutes without a touch inside the
admin surface (Quick Settings panel or the admin settings pages) ends the
session. Any PRESSED, PRESSING or CLICKED event inside those surfaces
refreshes it (LVGL stamps activity only on PRESSED, so the shell refreshes
its own counter). The session never survives reboot, deep sleep, or app
failure — it is RAM-only. Closing Quick Settings or the admin settings pages
keeps the session and banner active. An absolute 30-minute limit applies even
with continued activity. Sign-out or timeout clears the session, hides the
banner, and restores the locked UI. If the timeout fires while an admin settings page is
open — including while a text field is focused — the page closes through
the normal settings-restore path. The 3-minute timeout is uniform: no
per-state pausing.

**Post-authentication settings scope.** Successful PIN entry returns to Quick
Settings. Its gear opens a kiosk-restricted settings page, built from existing
Personal Settings controls:

- Brightness (duplicated from the public panel; present in both)
- Wi-Fi connect/disconnect/forget and network diagnostics
- Sleep timeout and display configuration
- Read-only system information (firmware version, IP, uptime)
- Soft restart after a confirmation dialog

The list above describes the restricted page before the intermediate Personal
Settings override. Apply the plan's final option choices in the next increment.

Current Settings policy (2026-12-12): retain Network, Display & Power, Sound,
Region & Time and System, including Location, timer sounds and Check for Updates.
Reuse Personal controls and order. Closing Settings keeps the admin session.
Separate board/mode/kiosk-app update feeds and compatibility checks are a
following increment: the current updater still uses a shared stable feed and
hard-coded S3 target, so kiosk update readiness is not established.

Permanently blocked even while authenticated: Manage Apps, developer tools,
language/gesture configuration, any launcher
or app-switch surface, and the LAN control API / USB installer (they stay
disabled in kiosk builds regardless of session state).

### All decisions resolved (2026-12-11)

- **Timeout:** 3 minutes, uniform.
- **PIN length:** exactly 6 digits (mobile-phone PIN convention).
- **Brightness in admin page:** yes — present in both the public panel and the authenticated settings page.
- **PIN recovery:** serial-console single-use token; GPIO2 at power-on triggers it when that button is wired (reader PCB), serial-only otherwise. GPIO2 must never be assumed present in deployment code.

## Design review checklist

Use this checklist at the phase gates in the system architecture:

- [ ] Every visible control has an allowed action in the active mode.
- [ ] Every input route has a policy, including gesture, touch, physical button, USB, LAN, reboot, and crash recovery.
- [ ] Kiosk mode cannot reach Personal app selection through ordinary user actions or persisted settings.
- [ ] Maintenance and recovery do not expose a general launcher to customers.
- [ ] Failure messages reveal no credentials, tokens, personal data, or sensitive system details.
- [ ] Required accessibility and deployment-specific customer tasks remain possible.
- [ ] The same changes preserve Personal-mode navigation and app management.

## Design decisions and deferred questions

| Topic | Current decision | Phase |
|---|---|---|
| Mode switching | Build-time deployment choice; no live switching | 2 |
| Kiosk app identity | Firmware-approved stable app ID mapped to a compiled factory | 2–3 |
| Customer escape to launcher | Not permitted | 3–4 |
| General Settings overlay | Not available to ordinary kiosk users | 4 |
| Network provisioning | Deployment-specific narrow function, if required | 4–5 |
| Admin credentials and service entry | On-device admin PIN (no default; serial-token provisioning); kiosk-restricted settings page after auth; parameters user-confirmed 2026-12-11 and implemented | 4 |
| Missing app / crash loop | Restricted recovery, never Personal launcher | 6 |
| Payment-terminal security claim | Out of scope for Crystal OS dual-mode work | All |


---

## Restored original reference (v0.17.0)

> **Historical reference:** The content below is restored verbatim from the `v0.17.0` release so the original material remains available. It predates the phased implementation and is not evidence that the described APIs, security controls, or behavior existed in the firmware. Check the current phase tracker above and the source tree before using any sample.

# Crystal OS Dual-Mode Design Guide

**Author:** Crystal OS Team
**Created:** 2025-01-23
**Status:** Design Reference
**Related:** DUAL_MODE_SYSTEM_ARCHITECTURE.md, DUAL_MODE_CODE_GUIDE.md

## 1. Introduction

This guide provides design principles, UI/UX patterns, and architectural decisions for implementing dual-mode support (Personal and Kiosk) in Crystal OS. Use this document to maintain consistency and make informed design decisions during implementation.

---

## 2. Design Philosophy

### 2.1 Core Principles

**Principle 1: Separation of Concerns**
- OS services (HAL, networking, storage) are **mode-agnostic**
- Shell behavior (startup, navigation) is **mode-aware**
- Apps are **mode-oblivious** (same lifecycle regardless of mode)

**Principle 2: Configuration Over Code**
- Mode selection via Kconfig, not runtime switches
- Same codebase builds both modes
- No `#ifdef PERSONAL_MODE` scattered through app code

**Principle 3: Progressive Disclosure**
- Personal mode: full feature set
- Kiosk mode: essential features visible, advanced features locked
- Both modes share the same Settings overlay, different panel visibility

**Principle 4: Fail-Safe Defaults**
- Kiosk mode defaults to maximum security (Home disabled, admin lock enabled)
- Personal mode defaults to maximum usability (all features accessible)

### 2.2 Anti-Patterns to Avoid

❌ **Runtime mode switching** — once flashed, mode is fixed
❌ **Duplicated code paths** — use conditionals at boundaries only
❌ **Mode-specific bugs** — test both modes for every OS change
❌ **Leaky abstractions** — apps shouldn't know if they're in kiosk mode

---

## 3. User Experience Design

### 3.1 Personal Mode UX Flow

```mermaid
flowchart TD
    BOOT[Device boots] --> SPLASH[Crystal OS splash]
    SPLASH --> LAUNCHER[Launcher shows installed apps]
    LAUNCHER --> USER_PICK{User taps app}
    USER_PICK --> APP_OPEN[App opens fullscreen]
    APP_OPEN --> USER_ACTION{User action}
    USER_ACTION -->|Home gesture| LAUNCHER
    USER_ACTION -->|Back gesture| APP_BACK[App handles back]
    APP_BACK -->|Not handled| LAUNCHER
    USER_ACTION -->|Settings| SETTINGS[Settings overlay]
    SETTINGS --> APP_OPEN
```

**Key characteristics:**
- User controls navigation
- Multiple apps available
- Settings always accessible
- Home returns to launcher (control center)

### 3.2 Kiosk Mode UX Flow

```mermaid
flowchart TD
    BOOT[Device boots] --> SPLASH[App splash screen]
    SPLASH --> APP[App opens directly]
    APP --> USER_ACTION{User action}
    USER_ACTION -->|Home gesture| DISABLED[Gesture disabled or handled by app]
    USER_ACTION -->|Back gesture| APP_BACK[App handles back internally]
    USER_ACTION -->|Settings| SETTINGS[Settings overlay - limited panels]
    SETTINGS --> ESSENTIAL[WiFi, Network, System, Display]
    SETTINGS --> ADMIN_LOCK{Admin unlocked?}
    ADMIN_LOCK -->|No| UNLOCK[Show unlock button]
    ADMIN_LOCK -->|Yes| ADVANCED[Show advanced panels]
    SETTINGS --> APP
```

**Key characteristics:**
- System controls navigation
- Single app always running
- Settings accessible but limited
- No escape to other apps
- Admin unlock gates advanced features

### 3.3 Navigation Patterns

#### Personal Mode Navigation

| Gesture | From Launcher | From App | From Settings |
|---------|---------------|----------|---------------|
| **Home** | (Already home) | → Launcher | → Close Settings |
| **Back** | (No effect) | → App handles, then Launcher | → Close Settings |
| **Settings** | Open Settings | Open Settings | (Already open) |

#### Kiosk Mode Navigation

| Gesture | From App | From Settings |
|---------|----------|---------------|
| **Home** | Disabled or → App's onBack() | → Close Settings |
| **Back** | → App handles internally | → Close Settings |
| **Settings** | Open Settings (limited) | (Already open) |

---

## 4. Visual Design

### 4.1 Kiosk Mode Indicators

**Decision:** Kiosk mode has **no visible mode indicator** to end users.

**Rationale:**
- End users don't need to know it's kiosk mode
- Mode is an administrative concern, not a user concern
- Visual clarity: don't clutter UI with meta-information

**Admin visibility:**
- Settings → System panel shows "Deployment: Kiosk Mode"
- Web portal (if present) shows mode in header
- Boot logs show mode selection

### 4.2 Settings Overlay Layout

#### Personal Mode Settings Menu

```
┌─────────────────────────────────┐
│  Settings                   [X] │
├─────────────────────────────────┤
│  📶  WiFi                       │
│  🌐  Network Diagnostics        │
│  🖥️  System Information         │
│  💡  Display & Brightness       │
│  📦  Installed Apps             │
│  🌍  Language                   │
│  👆  Gestures                   │
│  🔧  Developer Options          │
└─────────────────────────────────┘
```

#### Kiosk Mode Settings Menu (Locked)

```
┌─────────────────────────────────┐
│  Settings                   [X] │
├─────────────────────────────────┤
│  📶  WiFi                       │
│  🌐  Network Diagnostics        │
│  🖥️  System Information         │
│  💡  Display & Brightness       │
├─────────────────────────────────┤
│  🔒  Admin Access               │  ← Unlock button
└─────────────────────────────────┘
```

#### Kiosk Mode Settings Menu (Unlocked)

```
┌─────────────────────────────────┐
│  Settings         [🔓 Lock]  [X]│
├─────────────────────────────────┤
│  📶  WiFi                       │
│  🌐  Network Diagnostics        │
│  🖥️  System Information         │
│  💡  Display & Brightness       │
├─────────────────────────────────┤
│  🔧  Advanced Settings          │  ← Now visible
│  🔄  Restart Device             │
│  📊  Logs & Diagnostics         │
└─────────────────────────────────┘
```

**Design notes:**
- Essential panels always visible (no unlock needed for WiFi/Network)
- Separator line divides essential from admin-locked content
- Unlock state shown in header ("🔓 Lock" button to re-lock)
- Timeout indicator optional (small timer in header)

### 4.3 Admin Unlock Flow

#### PIN Entry Screen

```
┌─────────────────────────────────┐
│  Admin Authentication       [X] │
├─────────────────────────────────┤
│                                 │
│         Enter Admin PIN         │
│                                 │
│    ┌───┬───┬───┬───┬───┬───┐   │
│    │ ● │ ● │ ● │ ● │   │   │   │  (dots for entered digits)
│    └───┴───┴───┴───┴───┴───┘   │
│                                 │
│    ┌───┬───┬───┐               │
│    │ 1 │ 2 │ 3 │               │
│    ├───┼───┼───┤               │
│    │ 4 │ 5 │ 6 │               │
│    ├───┼───┼───┤               │
│    │ 7 │ 8 │ 9 │               │
│    ├───┼───┼───┤               │
│    │ ⌫ │ 0 │ ✓ │               │
│    └───┴───┴───┘               │
│                                 │
│  Can't access? Use web portal   │
│  at https://[device-ip]:443     │
└─────────────────────────────────┘
```

**Design notes:**
- 4-6 digit PIN typical (configurable)
- Dots show entry progress
- Backspace to correct mistakes
- Check mark submits
- Web portal escape hatch always shown

#### Web Token Entry

Alternative to PIN: web portal generates 6-digit code, admin enters on device.

**Flow:**
1. Admin opens web portal, logs in with password
2. Portal page has "Unlock Device Settings" button
3. Click shows 6-digit code (e.g., "487293") valid for 5 minutes
4. Admin taps "Admin Access" on device Settings
5. Chooses "Web Code" instead of PIN
6. Enters 6-digit code
7. Device unlocks

**Design notes:**
- Useful when admin forgets PIN
- Requires network connectivity
- Code expires quickly (5 min)

---

## 5. Information Architecture

### 5.1 Settings Panel Organization

#### Essential Panels (Both Modes)

**WiFi**
- Scan and connect to networks
- Show current connection (SSID, signal strength, IP)
- Forget network option

**Network Diagnostics**
- Ping test (8.8.8.8, custom host)
- DNS lookup test
- Connection status (connected/disconnected)
- NTP sync status

**System Information**
- Device ID (from config)
- Firmware version
- Uptime
- Memory usage (DRAM, PSRAM)
- Storage usage
- Deployment mode (Personal / Kiosk)

**Display & Brightness**
- Brightness slider (0-100%)
- Sleep timeout (never, 1 min, 5 min, 15 min)
- Screen calibration (if touch is off)

#### Personal Mode Additional Panels

**Installed Apps**
- List of apps with install flags
- Toggle visibility in launcher
- App info (version, storage usage)

**Language**
- Select UI language (English, 中文, etc.)

**Gestures**
- Customize Home/Back gesture zones
- Sensitivity adjustment

**Developer Options**
- Enable USB debugging
- Show FPS counter
- LVGL memory monitor
- Task stack watermarks

#### Kiosk Mode Admin-Locked Panels

**Advanced Settings**
- Device configuration (room name, device name)
- Hardware pin assignments (GPIO)
- Link to web portal for full config

**Restart Device**
- Soft restart (app restart)
- Hard restart (full reboot)
- Safe mode (future)

**Logs & Diagnostics**
- Recent error logs
- Upload logs to server (future)
- System diagnostics snapshot

### 5.2 Configuration Hierarchy

**Where settings live:**

| Setting | Storage | Editable In |
|---------|---------|-------------|
| WiFi credentials | NVS (`nvs_wifi`) | Settings overlay (both modes) |
| Display brightness | NVS (`crystal_display`) | Settings overlay (both modes) |
| App install flags | NVS (`crystal_apps`) | Settings overlay (Personal only) |
| Language | NVS (`crystal_i18n`) | Settings overlay (Personal only) |
| Admin PIN hash | NVS (`crystal_admin`) | Web portal (Kiosk only) |
| Kiosk app config | NVS (`crystal_kiosk_config`) | Web portal (Kiosk only) |
| Developer options | NVS (`crystal_dev`) | Settings overlay (Personal only) |

**Configuration precedence:**
1. NVS stored settings (highest priority)
2. Kconfig compile-time defaults
3. Code-defined fallbacks (lowest priority)

---

## 6. State Management

### 6.1 Shell State Machine

#### Personal Mode States

```mermaid
stateDiagram-v2
    [*] --> Booting
    Booting --> Launcher: HAL initialized
    Launcher --> AppRunning: User launches app
    AppRunning --> Launcher: Home gesture
    AppRunning --> SettingsOpen: Settings button
    Launcher --> SettingsOpen: Settings button
    SettingsOpen --> Launcher: Close settings (from launcher)
    SettingsOpen --> AppRunning: Close settings (from app)
```

#### Kiosk Mode States

```mermaid
stateDiagram-v2
    [*] --> Booting
    Booting --> AppRunning: Kiosk app started
    AppRunning --> SettingsOpen: Settings button
    SettingsOpen --> AppRunning: Close settings
    AppRunning --> Crashed: App exception
    Crashed --> AppRunning: Auto-restart (1 sec delay)
    Crashed --> FatalError: Restart failed 3 times
```

**Key differences:**
- Personal mode has explicit Launcher state
- Kiosk mode skips launcher, stays in AppRunning
- Kiosk mode has crash recovery → restart loop
- Personal mode has escape hatch (launcher) on crash

### 6.2 Admin Authentication State

```mermaid
stateDiagram-v2
    [*] --> Locked
    Locked --> PINEntry: User taps "Admin Access"
    Locked --> WebTokenEntry: User chooses web code
    PINEntry --> Unlocked: Correct PIN
    PINEntry --> Locked: Incorrect PIN (show error)
    WebTokenEntry --> Unlocked: Valid token
    WebTokenEntry --> Locked: Invalid token
    Unlocked --> Locked: 5 min timeout
    Unlocked --> Locked: User taps "Lock"
    Unlocked --> Locked: Settings closed
```

**State persistence:**
- Unlocked state is **session-only** (RAM, not NVS)
- Closing Settings always locks
- Timeout resets on any Settings interaction
- Reboot always starts locked

---

## 7. Error Handling & Recovery

### 7.1 Boot Failure Scenarios

#### Personal Mode Boot Failure

**Symptom:** Launcher fails to construct or no apps available

**Response:**
1. Show error screen: "Launcher unavailable - Contact support"
2. Offer Settings button (diagnostics may help)
3. Wait for user action (no auto-restart loop)

**Rationale:** Personal device, user can seek help or reflash

#### Kiosk Mode Boot Failure

**Symptom:** Kiosk app fails to start

**Response:**
1. Show error screen: "Application unavailable - Contact administrator"
2. Display device ID and IP address (for remote support)
3. Offer Settings button (admin can check network, logs)
4. Auto-retry after 60 seconds (up to 3 attempts)
5. After 3 failures, stay in error state (no infinite loop)

**Rationale:** Kiosk device needs autonomous recovery, but not infinite crashes

### 7.2 Runtime Failure Scenarios

#### App Crash in Personal Mode

**Response:**
1. Catch exception in shell
2. Log error to NVS (last crash reason)
3. Return to launcher
4. Show toast: "App crashed - See system logs"

#### App Crash in Kiosk Mode

**Response:**
1. Catch exception in shell
2. Log error to NVS with timestamp
3. Wait 1 second (avoid tight loop)
4. Restart app (call onCreate again)
5. If 3 consecutive crashes within 60 seconds, enter safe mode

**Safe mode:**
- Show error screen with device ID
- Settings accessible (admin can check logs, change config)
- Manual restart button (try again)

### 7.3 Network Failures

**Symptom:** WiFi disconnected, NTP sync failed, etc.

**Response (both modes):**
1. Show non-blocking notification: "Network disconnected"
2. Apps continue running (use cached data if available)
3. Background retry (exponential backoff)
4. Update notification when reconnected: "Network restored"

**Design principle:** Network is unreliable, apps must tolerate outages

---

## 8. Security Considerations

### 8.1 Kiosk Mode Lockdown Design

**Threat model:**
- **Curious user** tries to access unrelated apps → Home gesture disabled
- **Malicious user** tries to bypass kiosk app → No launcher, no escape
- **Admin impersonator** tries to unlock Settings → PIN/password required
- **Physical attacker** extracts NVS → Credentials are hashed, not plaintext

**Security layers:**

1. **Compile-time:** Launcher not compiled in kiosk firmware
2. **Runtime:** Shell only registers kiosk app, no app switching API
3. **Gesture:** Home disabled or forwarded to app (not to launcher)
4. **Settings:** Admin panels hidden until authenticated
5. **Storage:** Admin PIN stored as SHA-256 hash
6. **Network:** Web portal uses TLS (even self-signed better than plaintext)

### 8.2 Admin Authentication Design

**PIN Requirements:**
- Length: 4-16 digits
- Stored as SHA-256(PIN) in NVS `crystal_admin::admin_pin`
- Factory default: hash of "000000" (must change on first setup)
- Failed attempts logged (future: lockout after N failures)

**Web Token Flow:**
1. Admin logs into web portal with password (separate from PIN)
2. Portal generates random 32-byte token
3. Token stored in NVS `crystal_admin::web_token` with 5-min TTL
4. Portal shows first 6 hex chars as 6-digit code
5. Device verifies by hashing entered code, comparing to token
6. Match unlocks device, clears token

**Why both PIN and web?**
- PIN: Quick access for trusted admins
- Web: Recovery when PIN forgotten
- Web: Remote unlock (admin doesn't need physical access)

### 8.3 Data Protection

| Data Type | Storage | Protection |
|-----------|---------|------------|
| WiFi password | NVS (encrypted partition) | ESP-IDF NVS encryption |
| Admin PIN | NVS `crystal_admin` | SHA-256 hash |
| Web portal password | NVS `crystal_admin` (kiosk app-specific) | bcrypt hash |
| App data | NVS or FAT partition | No encryption (app-specific) |
| Logs (card reader) | FAT partition | Plaintext (non-sensitive) |

**Recommendation:** Enable NVS encryption for production kiosk deployments
```
idf.py menuconfig
→ Security features
→ Enable NVS encryption
```

---

## 9. Accessibility & Localization

### 9.1 Accessibility Requirements

**Touch targets:**
- Minimum 44×44 px (LVGL default)
- Buttons have clear pressed state
- Error messages use color + text (not color alone)

**Text:**
- Minimum font size: 16 px for body text
- High contrast (WCAG AA: 4.5:1 for normal text)
- No critical info conveyed by color alone

**Feedback:**
- Visual (color change, toast message)
- Optional audio (buzzer/chime if hardware present)
- State changes have clear visual confirmation

### 9.2 Localization Strategy

**Language selection:**
- Personal mode: user selects in Settings → Language
- Kiosk mode: set in app config (e.g., card reader has Language setting)

**String storage:**
- English strings: compiled into firmware (default)
- Other languages: JSON files in storage partition
- Format: `{"key": "translated_text"}`

**Example:**
```json
{
  "settings.wifi.title": "WiFi Settings",
  "settings.wifi.scan": "Scan Networks",
  "settings.wifi.connected": "Connected to %s",
  "settings.wifi.disconnect": "Disconnect",
  "settings.admin.unlock": "Admin Access",
  "settings.admin.pin_prompt": "Enter Admin PIN"
}
```

**RTL support (future):**
- Use LVGL's built-in RTL (right-to-left) text rendering
- Mirror layouts for Arabic, Hebrew
- Test with actual RTL strings, not English

---

## 10. Performance & Optimization

### 10.1 Boot Time Targets

| Mode | Target | Measured |
|------|--------|----------|
| Personal mode | <8 seconds | TBD |
| Kiosk mode | <5 seconds | TBD |

**Optimization strategies:**
- Kiosk mode skips launcher construction (saves 1-2 sec)
- Lazy load Settings panels (construct on first open)
- Parallel init: HAL, networking, app construction

### 10.2 Memory Optimization

**Kiosk mode advantages:**
- No launcher app (~50 KB saved)
- No app registry for multiple apps (~30 KB saved)
- Single app means no pause/resume overhead

**Shared optimization:**
- Use PSRAM for large buffers (SFTP, JSON parsing)
- Release Settings overlay widgets when closed (don't keep in RAM)
- LVGL caching: balance speed vs. memory

### 10.3 Responsiveness

**UI thread priorities:**
- LVGL task: highest (smooth rendering)
- Touch input: high (responsive gestures)
- Background tasks (SFTP, logs): low (don't block UI)

**Non-blocking design:**
- Long operations (SFTP, NTP) run in separate tasks
- Use message queues to communicate results to UI
- Never block LVGL task for >10 ms

---

## 11. Testing & Validation

### 11.1 Design Validation Checklist

#### Mode Switching
- [ ] Cannot switch modes at runtime (Kconfig enforced)
- [ ] Firmware flashed with Personal mode boots to launcher
- [ ] Firmware flashed with Kiosk mode boots to target app

#### Navigation
- [ ] Personal mode: Home returns to launcher from any app
- [ ] Kiosk mode: Home disabled (or forwarded to app)
- [ ] Settings overlay opens/closes in both modes
- [ ] Back gesture works as expected in both modes

#### Admin Authentication
- [ ] Default PIN "000000" unlocks on first boot
- [ ] Changed PIN persists across reboots
- [ ] Incorrect PIN shows error, does not unlock
- [ ] Web token unlocks device
- [ ] Expired token (>5 min) does not unlock
- [ ] Unlocked state times out after 5 min inactivity
- [ ] Closing Settings locks automatically

#### Settings Content
- [ ] Personal mode shows all panels
- [ ] Kiosk mode shows only essential panels when locked
- [ ] Kiosk mode shows advanced panels when unlocked
- [ ] WiFi settings work identically in both modes
- [ ] Network diagnostics work identically in both modes

#### Error Recovery
- [ ] Personal mode returns to launcher on app crash
- [ ] Kiosk mode restarts app on crash
- [ ] Kiosk mode enters safe mode after 3 rapid crashes
- [ ] Safe mode allows Settings access for troubleshooting

### 11.2 Usability Testing

**Scenarios to test with real users:**

**Personal mode:**
1. User launches multiple apps, switches between them
2. User configures WiFi via Settings
3. User changes language, sees UI update
4. User encounters app crash, returns to launcher

**Kiosk mode:**
1. User approaches kiosk, sees app immediately (no launcher)
2. User tries Home gesture, nothing happens (or app handles it)
3. User opens Settings, sees limited menu
4. Admin arrives, unlocks Settings with PIN
5. Admin configures network, locks Settings, leaves
6. 5 minutes pass, Settings auto-locks
7. App crashes, user sees brief restart, app reappears

---

## 12. Future Enhancements

### 12.1 Multi-App Kiosk Mode

**Use case:** Kiosk with 2-3 related apps (e.g., card reader + system status viewer)

**Design:**
- Compile multiple apps, but start with designated primary app
- Home gesture cycles between kiosk-approved apps (not full launcher)
- Settings shows "Switch App" panel (admin-locked)

**Implementation notes:**
- Kconfig: `CRYSTAL_KIOSK_APPS` (comma-separated list)
- Shell: register multiple apps, custom app switcher UI

### 12.2 Role-Based Settings

**Use case:** Different admin levels (operator vs. superadmin)

**Design:**
- Operator PIN: unlocks network/display settings only
- Superadmin PIN: unlocks full advanced settings
- Web portal has role assignment

**Implementation notes:**
- NVS: `operator_pin_hash`, `admin_pin_hash`
- Settings: check role before showing panels

### 12.3 Remote Management

**Use case:** Fleet of kiosk devices, centralized control

**Design:**
- Devices phone home to management server
- Server pushes config updates, firmware OTA
- Admin portal shows all devices, their status

**Implementation notes:**
- Requires HTTPS client, certificate management
- Security: mutual TLS (device certs + server cert)
- Out of scope for v1

---

## 13. Design Decisions Log

| Date | Decision | Rationale |
|------|----------|-----------|
| 2025-01-23 | Kiosk mode has no visible mode indicator | End users don't need to know, reduces UI clutter |
| 2025-01-23 | Essential Settings panels (WiFi, Network) always accessible | Admin needs diagnostics when troubleshooting |
| 2025-01-23 | Admin unlock requires explicit action (not automatic timeout) | Security: locked by default, unlock is deliberate |
| 2025-01-23 | Kiosk app crash → auto-restart (not safe mode immediately) | Availability: transient errors shouldn't require admin |
| 2025-01-23 | Personal mode launcher shown on app crash | Usability: user can try different app or access Settings |
| 2025-01-23 | Web token expires after 5 minutes | Security: temporary unlock window, can't be reused later |
| 2025-01-23 | Settings overlay closes → auto-lock | Security: prevent walk-away unlocked device |

---

## 14. Summary

**Design pillars:**
1. **Mode transparency** — apps don't know or care about mode
2. **Shared UI** — Settings overlay adapts, doesn't duplicate
3. **Security by default** — kiosk locked down, requires explicit unlock
4. **Graceful degradation** — network failures, crashes handled cleanly
5. **Admin empowerment** — diagnostics always accessible, advanced settings unlockable

**Key design artifacts:**
- State machines (shell, admin auth)
- UI mockups (Settings panels, PIN entry)
- Security model (PIN hash, web token)
- Error recovery flows

**Next steps:**
1. Review this design guide with stakeholders
2. Use as reference during implementation (see CODE_GUIDE.md)
3. Update design decisions log as architecture evolves

---

**End of Design Guide**
