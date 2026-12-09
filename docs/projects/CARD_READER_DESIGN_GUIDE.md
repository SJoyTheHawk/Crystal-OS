# Card Reader Design Guide

**Author:** Crystal OS Team  
**Created:** 2025-01-23  
**Status:** Design Reference  
**Related:** CARD_READER_DEVELOPMENT_PLAN.md, CARD_READER_CODE_GUIDE.md

## 1. Introduction

This guide provides design principles, UI/UX patterns, and architectural decisions for the HKU ITS Smartcard Reader port to ESP32-S3 Crystal OS. Use this document to maintain design consistency with the original Python/Raspberry Pi implementation while adapting to the square display format and embedded constraints.

---

## 2. Design Philosophy

### 2.1 Core Principles

**Principle 1: Maintain Authorization Logic**
- Port Python authorization rules exactly, don't simplify
- Walk-in, booked, admin override, grace periods must work identically
- Unit tests verify equivalence

**Principle 2: Adapt UI, Not Functionality**
- Square 480×480 display requires new layout
- Core information (session state, times, next booking) stays visible
- Simplify visual hierarchy for smaller screen

**Principle 3: Equipment Control is Primary**
- GPIO interlock state is authoritative (not just UI feedback)
- Failed log write = reject card presentation (don't risk state corruption)
- Time gate is strict (no cards accepted until NTP synced)

**Principle 4: Fail Transparent**
- Network failures don't stop local operation (use cached list)
- Show errors prominently (admin needs to know when things fail)
- Recovery paths always visible (how to fix the problem)

### 2.2 Design Constraints

**Hardware:**
- 480×480 RGB LCD (not 800×480 like Raspberry Pi)
- Touch screen (no keyboard/mouse)
- No physical button (future: emergency stop button)
- Interlock relay, LED, buzzer

**Software:**
- Single-purpose kiosk (no app switching)
- Local authorization (no server round-trip on card presentation)
- 30-day log retention (storage limited compared to Pi)
- Web portal for admin (no desktop GUI tools)

**Operational:**
- Public-facing (users are not admins)
- Unattended (must recover from errors autonomously)
- 24/7 uptime (no manual daily restart)

---

## 3. User Experience Design

### 3.1 User Roles

**End User (Student/Staff):**
- Presents card to check in/out
- Sees session status (time remaining, next booking)
- Cannot access Settings or admin features
- Error messages guide them (e.g., "Reserved - come back at 14:15")

**Admin (Lab Manager):**
- Configures device via web portal
- Checks network status via Settings overlay
- Downloads logs from SFTP server (not from device)
- Troubleshoots failures (NTP, SFTP, card reader)

**Service Technician:**
- Reflashes firmware
- Replaces hardware
- Accesses serial console for diagnostics

### 3.2 User Journey: Check-In (Walk-In)

```mermaid
journey
    title Walk-In User Check-In
    section Arrival
      Approach equipment: 5: User
      Read display (idle): 4: User
      Present card: 5: User
    section Processing
      Card reader scans: 5: System
      Authorization check: 5: System
      Log write: 5: System
      Interlock ON: 5: System
    section Feedback
      Success beep: 5: System
      Display updates: 5: User
      Equipment powers on: 5: User
      Start work: 5: User
```

**Pain points to avoid:**
- Slow response (>500 ms feels broken)
- Unclear error messages ("Error 23" means nothing)
- No feedback (did it work? is equipment on?)

### 3.3 User Journey: Check-In (Booked)

**Happy path:** Same as walk-in, but display shows booking info.

**Failure path:**
1. User arrives 20 minutes early (before booking)
2. Card presented
3. Display shows: "Booking starts at 14:00 (in 20 min)"
4. User waits
5. Presents card again at 14:00
6. Check-in succeeds

**Design principle:** Time-based rejections show when user can retry.

### 3.4 User Journey: Admin Override

1. Equipment in use (User A checked in)
2. Admin presents card
3. Display shows: "Override? Tap again to confirm"
4. Admin taps again within 10 seconds
5. User A checked out (logged at 1 second before override)
6. Admin checked in
7. Equipment stays ON (no power cycle)

**Design principle:** Two-tap override prevents accidental kicks.

---

## 4. Visual Design

### 4.1 Screen Layout (480×480)

#### Idle State

```
┌────────────────────────────────────┐
│  Electronics Lab A          [WiFi] │  ← Header (device context)
│  3D Printer Station                │
├────────────────────────────────────┤
│                                    │
│          [Large Icon]              │  ← Visual state indicator
│         💳  Tap Card               │     (card icon, centered)
│                                    │
│                                    │
│    Next Booking: 14:00-16:00       │  ← Upcoming reservation
│                                    │
├────────────────────────────────────┤
│  [Activity Banner]                 │  ← Downloads/uploads
│  ⬇ Updating access list...         │
└────────────────────────────────────┘
```

#### Active Session (Booked User)

```
┌────────────────────────────────────┐
│  Electronics Lab A          [WiFi] │
│  3D Printer Station                │
├────────────────────────────────────┤
│                                    │
│       [Running Icon]               │  ← Green checkmark/clock
│                                    │
│    Session Ends: 16:00             │  ← Large, prominent
│    (1h 23m remaining)              │
│                                    │
│    Next: 16:00-18:00               │  ← Next booking
│                                    │
├────────────────────────────────────┤
│  💳  Tap to check out              │  ← Action available
└────────────────────────────────────┘
```

#### Active Session (Walk-In)

```
┌────────────────────────────────────┐
│  Electronics Lab A          [WiFi] │
│  3D Printer Station                │
├────────────────────────────────────┤
│                                    │
│       [Running Icon]               │
│                                    │
│    Walk-in Session                 │
│    Ends: 14:00 (next booking)      │
│    (45m remaining)                 │
│                                    │
│    Next: 14:00-16:00               │
│                                    │
├────────────────────────────────────┤
│  💳  Tap to check out              │
└────────────────────────────────────┘
```

#### Overtime State

```
┌────────────────────────────────────┐
│  Electronics Lab A          [WiFi] │
│  3D Printer Station                │
├────────────────────────────────────┤
│                                    │
│       [Warning Icon]               │  ← Amber/red
│                                    │
│    Session Overtime                │  ← Prominent warning
│    Please check out                │
│                                    │
│    Equipment will remain ON        │  ← Clarify behavior
│                                    │
├────────────────────────────────────┤
│  💳  Tap to check out              │
└────────────────────────────────────┘
```

### 4.2 Color Palette

| State | Background | Primary Text | Accent | Icon |
|-------|------------|--------------|--------|------|
| **Idle** | #F5F5F5 (light gray) | #212121 (dark gray) | #2196F3 (blue) | 💳 Card |
| **Running** | #E8F5E9 (light green) | #1B5E20 (dark green) | #4CAF50 (green) | ✓ Check |
| **Admin Override** | #FFF3E0 (light amber) | #E65100 (dark orange) | #FF9800 (orange) | 👤 Admin |
| **Overtime** | #FFEBEE (light red) | #B71C1C (dark red) | #F44336 (red) | ⚠ Warning |
| **Error** | #FFCDD2 (light red) | #B71C1C (dark red) | #F44336 (red) | ✗ Cross |

**Accessibility:** All color combinations meet WCAG AA contrast ratio (4.5:1).

### 4.3 Typography

**Font:** Montserrat (LVGL built-in, clean sans-serif)

| Element | Size | Weight | Usage |
|---------|------|--------|-------|
| Room Name | 24 px | Regular | Header top line |
| Device Name | 18 px | Light | Header subtitle |
| Session End Time | 48 px | Bold | Most important info |
| Time Remaining | 24 px | Regular | Secondary info |
| Next Booking | 20 px | Regular | Tertiary info |
| Action Prompt | 20 px | Regular | Bottom prompt |
| Banner | 16 px | Regular | Activity status |

**Hierarchy:** Session end time is largest (what user cares about most).

### 4.4 Icons & Symbols

**State icons (96×96 px):**
- Idle: 💳 Card (outline)
- Running: ✓ Checkmark in circle (green)
- Admin: 👤 Person with badge
- Overtime: ⚠ Warning triangle (amber)
- Error: ✗ Cross in circle (red)

**Use LVGL symbols where possible** (saves flash space):
- `LV_SYMBOL_CHARGE` for running
- `LV_SYMBOL_WARNING` for overtime
- `LV_SYMBOL_CLOSE` for errors
- Custom icons as PNGs for card/admin

### 4.5 Animations

**Keep minimal** (embedded system, power budget):
- State transitions: 200 ms fade (LVGL built-in)
- Overtime blink: 1 Hz flash (warning attention)
- Activity banner: slide in from bottom (100 ms)
- Card feedback popup: fade in/out (300 ms)

**No continuous animations** (spinner, pulsing) unless required (download in progress).

---

## 5. Information Architecture

### 5.1 Display Priority

**Always visible:**
1. Room name + device name (context)
2. Current session state (idle/running/overtime)
3. Next booking time (planning)

**Conditionally visible:**
4. Session end time (when active)
5. Time remaining (when active)
6. Activity banner (when downloading/uploading)
7. Card prompt (always, but changes text based on state)

**Temporarily visible:**
8. Card feedback message (2 seconds)
9. Error messages (5 seconds, or until dismissed)

### 5.2 Card Feedback Messages

| Result | Duration | Type | Message | Icon |
|--------|----------|------|---------|------|
| Check-in | 2s | Success | "Session started" | ✓ Green |
| Check-out | 2s | Success | "Session ended" | ✓ Green |
| Admin override | 2s | Success | "Admin override active" | 👤 Amber |
| Unregistered card | 5s | Error | "Card not registered" | ✗ Red |
| Blocked slot | 5s | Warning | "Time slot blocked" | ⚠ Amber |
| Reserved | 5s | Warning | "Reserved - starts at HH:MM" | ⚠ Amber |
| Equipment busy | 5s | Warning | "Equipment in use" | ⚠ Amber |
| Access list unavailable | 5s | Error | "Cannot verify - contact admin" | ✗ Red |
| Time not synced | 5s | Error | "Time sync required" | ✗ Red |

**Design principle:** Errors tell user what's wrong + who can fix it.

### 5.3 Activity Banner

**Purpose:** Show background work without blocking user.

**Content:**
- Download in progress: "⬇ Updating access list..."
- Upload in progress: "⬆ Uploading logs..."
- Download failed: "⚠ Access list update failed (cached copy active)"
- Upload failed: "⚠ Log upload failed (will retry)"

**Behavior:**
- Slides in from bottom when task starts
- Updates text as task progresses
- Slides out 3 seconds after task completes (success)
- Stays visible if task failed (until dismissed or next success)

---

## 6. State Machine Design

### 6.1 Session States

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> CheckedIn: Card presented (authorized)
    CheckedIn --> CheckedOut: Same card presented
    CheckedOut --> Idle: (session ends)
    CheckedIn --> AdminOverride: Admin card presented
    AdminOverride --> CheckedOut: Admin card presented again
    CheckedIn --> Overtime: Session end time reached
    Overtime --> CheckedOut: Same card presented
    CheckedOut --> CheckedIn: Card presented (new session)
    
    note right of Idle
        Interlock: OFF
        Display: Tap card
    end note
    
    note right of CheckedIn
        Interlock: ON
        Display: Session end, next booking
    end note
    
    note right of Overtime
        Interlock: ON (stays)
        Display: Overtime warning
    end note
```

**Key transitions:**
- Idle → CheckedIn: Authorized card (walk-in or booking match)
- CheckedIn → CheckedOut: Same card within 10 seconds
- CheckedIn → AdminOverride: Admin card (different user)
- CheckedIn → Overtime: Time-based (no card needed)

### 6.2 Startup States

```mermaid
stateDiagram-v2
    [*] --> Booting
    Booting --> NTPSync: HAL initialized
    NTPSync --> NTPRetry: Sync failed
    NTPRetry --> NTPSync: Wait 30s
    NTPSync --> Ready: Sync succeeded
    NTPRetry --> Failed: 10 attempts exhausted
    Ready --> Running: Access list loaded
    Failed --> [*]: Manual intervention required
    
    note right of NTPSync
        Display: "Syncing time (1/10)"
        Interlock: OFF
        Cards: Rejected
    end note
    
    note right of Ready
        Display: Restore last session
        Interlock: Restored from log
        Cards: Accepted
    end note
    
    note right of Failed
        Display: "Contact administrator"
        Settings: Accessible (diagnostics)
    end note
```

**Critical gate:** NTP must succeed before cards accepted.

### 6.3 Background Task States

**Access List Download:**
```mermaid
stateDiagram-v2
    [*] --> Scheduled
    Scheduled --> Connecting: Half-hour boundary
    Connecting --> Downloading: SSH connected
    Connecting --> Failed: Connection error
    Downloading --> Validating: File received
    Downloading --> Failed: Transfer error
    Validating --> Success: Valid JSON
    Validating --> Failed: Validation error
    Success --> Scheduled: Schedule next
    Failed --> Retry: Connection error?
    Retry --> Connecting: Wait 60s
    Failed --> Scheduled: Content error (wait next slot)
```

**Log Upload:**
```mermaid
stateDiagram-v2
    [*] --> Scheduled
    Scheduled --> ScanArchives: 03:00 + offset
    ScanArchives --> Uploading: Files to upload
    ScanArchives --> Success: Nothing to upload
    Uploading --> Success: All uploaded
    Uploading --> Failed: Upload error
    Success --> Scheduled: Schedule next day
    Failed --> Retry: Retry < 5?
    Retry --> Uploading: Wait 5 min
    Failed --> LongRetry: Retry >= 5
    LongRetry --> Scheduled: Wait 1 hour
```

---

## 7. Error Handling Design

### 7.1 Error Categories

**Critical (block operation):**
- NTP sync failed after 10 attempts
- Access list unavailable and no cached copy
- Log file corrupted (cannot read last state)
- GPIO initialization failed

**Degraded (show warning, continue):**
- Access list download failed (use cached copy)
- Log upload failed (retry later)
- Web portal failed to start (admin can't configure remotely)

**Transient (show briefly, auto-recover):**
- Card reader error (bad checksum, retry)
- Network disconnected (retry in background)
- SFTP timeout (retry with backoff)

### 7.2 Error Display Patterns

#### Critical Error Screen

```
┌────────────────────────────────────┐
│          ⚠ System Error            │
│                                    │
│  Time synchronization failed       │
│  after 10 attempts                 │
│                                    │
│  Contact administrator:            │
│  lab-admin@university.edu          │
│                                    │
│  Device ID: LAB_A_001              │
│  IP: 192.168.1.50                  │
│                                    │
│  [Open Settings] [Retry]           │
└────────────────────────────────────┘
```

**Key elements:**
- Clear error description (not error code)
- Contact info (who can help)
- Device ID (for support ticket)
- Recovery action (Settings for diagnostics)

#### Degraded State Banner

```
┌────────────────────────────────────┐
│  ⚠ Access list 48 hours old        │  ← Persistent banner
│    Last update failed              │
│    [Retry Now] [Details]           │
└────────────────────────────────────┘
```

**Design principle:** Degraded state is visible but doesn't block usage.

### 7.3 Recovery Paths

| Error | User Action | Admin Action |
|-------|-------------|--------------|
| NTP sync failed | Wait, check network in Settings | Check NTP server reachability, verify config |
| Access list unavailable | Contact admin | Check SFTP server, upload new list |
| Card reader error | Retry card, clean card | Check serial connection, restart device |
| Interlock stuck | Contact admin | Check relay wiring, test manually |
| Log upload failed | (None, automatic retry) | Check SFTP server, verify credentials |
| Overtime session | Present card to check out | (None, by design) |

---

## 8. Interaction Design

### 8.1 Touch Targets

**Minimum size:** 60×60 px (LVGL recommended 44×44, we go larger for public kiosk)

**Spacing:** 10 px minimum between targets

**Buttons:**
- Primary action (e.g., Retry): 200×60 px, prominent color
- Secondary action (e.g., Details): 180×50 px, neutral color
- Destructive action (e.g., Override): 200×60 px, red, requires confirmation

### 8.2 Gesture Support

**Primary interaction:** Card presentation (RFID reader, not touch)

**Touch used for:**
- Settings button (top-right corner)
- Error dialogs (dismiss, retry)
- Web portal link (future: QR code scan)

**No swipe gestures** (conflicts with Settings overlay from shell).

### 8.3 Feedback Design

**Visual feedback:**
- Button press: 50 ms color change
- State change: 200 ms fade
- Error: 300 ms shake animation (optional)

**Audio feedback:**
- Success: 200 ms tone (262 Hz, C4)
- Error: 3× 100 ms beeps (220 Hz, A3, with 100 ms gaps)
- Override confirm: 2× 150 ms tones (294 Hz, D4)

**Haptic feedback:** Not available (no vibration motor).

---

## 9. Accessibility & Localization

### 9.1 Accessibility Requirements

**Visual:**
- High contrast (4.5:1 minimum)
- Large text (20 px minimum for important info)
- Color + text for all states (not color alone)

**Auditory:**
- Buzzer feedback for card results
- Different tones for success/error

**Cognitive:**
- Simple language ("Tap card" not "Present RFID token")
- Consistent layout (same info always in same place)
- Clear error messages (what's wrong + how to fix)

### 9.2 Localization Strategy

**Languages:** English (primary), Traditional Chinese (secondary)

**String storage:**
- Hardcoded English strings in code (compile-time)
- Chinese strings in JSON file (runtime load)

**Localizable elements:**
- UI text (labels, buttons, messages)
- Error messages
- Time formats (12-hour vs 24-hour)
- Date formats (MM/DD vs DD/MM)

**Not localized:**
- Room name (from config, could be bilingual)
- Device name (from config)
- Logs (always English for consistency)

**Example string file:**

```json
{
  "idle.prompt": "輕觸卡片以開始",
  "session.ends": "會話結束時間",
  "session.remaining": "剩餘時間",
  "next.booking": "下一個預約",
  "error.unregistered": "卡片未登記",
  "error.reserved": "已被預約 - 開始時間 %s",
  "error.busy": "設備使用中"
}
```

---

## 10. Performance Design

### 10.1 Response Time Targets

| Action | Target | Maximum | Measured |
|--------|--------|---------|----------|
| Card scan to feedback | 300 ms | 500 ms | TBD |
| State change animation | 200 ms | 300 ms | TBD |
| Settings overlay open | 150 ms | 250 ms | TBD |
| Web portal page load | 1 s | 2 s | TBD |
| SFTP download | 2 s | 5 s | TBD |
| SFTP upload | 3 s | 10 s | TBD |
| NTP sync | 1 s | 3 s | TBD |

**User perception:**
- <100 ms: Instant
- 100-300 ms: Responsive
- 300-1000 ms: Acceptable with feedback
- >1000 ms: Slow, needs progress indicator

### 10.2 UI Rendering Optimization

**Strategies:**
- Use LVGL's built-in widgets (pre-optimized)
- Avoid transparency where possible (blending is slow)
- Cache rendered text (don't re-render every frame)
- Use simple shapes (rectangles, circles) over complex paths
- Limit animation to essential feedback only

**Profiling:**
- LVGL `lv_refr_set_disp_trig_delay()` for frame pacing
- Monitor task watermarks (stack usage)
- Check heap fragmentation (every 1 hour)

---

## 11. Security Design

### 11.1 Threat Model

**Threats in scope:**
- Curious user tries to access Settings (admin lock prevents)
- Malicious user tries fake card (checksum, card ID validation)
- Man-in-the-middle SFTP (SSH host key verification)
- Physical access to device (NVS encryption optional)

**Threats out of scope:**
- Cloned cards (server-side issue, not device)
- DDoS on web portal (local network only)
- Firmware reverse engineering (non-commercial license)

### 11.2 Security Layers

**Layer 1: Physical**
- Device mounted securely (screws, not velcro)
- Card reader enclosed (no access to wiring)
- GPIO interlock enclosed (can't bypass with jumper)

**Layer 2: Network**
- SFTP uses SSH host key verification (no TOFU)
- TLS for web portal (self-signed acceptable, not plaintext)
- NTP from trusted server (stdtime.gov.hk)

**Layer 3: Application**
- Admin PIN stored as SHA-256 hash
- Settings locked in kiosk mode (from DUAL_MODE_DESIGN_GUIDE.md)
- Failed card attempts logged (future: lockout after N failures)

**Layer 4: Data**
- NVS encryption optional (enable for production)
- Logs contain card IDs (acceptable, not sensitive)
- No passwords in logs

### 11.3 Privacy Considerations

**Data collected:**
- Card ID (required for authorization)
- Session times (required for logging)
- Access list (booking names, card IDs)

**Data not collected:**
- Fingerprints, photos, biometrics
- Personal contact info
- Activity beyond equipment usage

**Data retention:**
- Logs: 30 days on device, indefinite on server
- Access list: 3 days max on device (rejected if older)
- Crash logs: Until uploaded

**GDPR compliance:**
- Card ID is pseudonymous (not directly identifying)
- Logs are business records (legitimate interest)
- Users can request deletion from server (out of scope for device)

---

## 12. Admin Interface Design (Web Portal)

### 12.1 Portal Layout

**URL:** `https://[device-ip]:443`

**Pages:**
1. **Login** — Password authentication
2. **Dashboard** — Current status snapshot
3. **Settings** — Device configuration
4. **Logs** (future) — Recent events
5. **Firmware** (future) — OTA update

### 12.2 Dashboard Design

```
┌───────────────────────────────────────────┐
│  HKU ITS Card Reader - LAB_A_001          │
│  [Logout]                                 │
├───────────────────────────────────────────┤
│  Status                                   │
│  ● Online                                 │
│  Uptime: 3d 14h 27m                       │
│                                           │
│  Current Session                          │
│  User: 1234567890                         │
│  Started: 13:47                           │
│  Ends: 16:00                              │
│  State: Running                           │
│                                           │
│  Network                                  │
│  WiFi: University-5G (Signal: -42 dBm)    │
│  IP: 192.168.1.50                         │
│  NTP: Synced (stdtime.gov.hk)             │
│                                           │
│  File Operations                          │
│  Access List: 2025-01-23 10:30 (OK)       │
│  Last Upload: 2025-01-23 03:05 (OK)       │
│                                           │
│  [Unlock Device Settings]                 │
│  [Refresh Access List Now]                │
│  [Upload Logs Now]                        │
└───────────────────────────────────────────┘
```

**Design notes:**
- Read-only snapshot (no PII like user names)
- Action buttons for immediate tasks
- Clear status indicators (●/✗ for quick scan)

### 12.3 Settings Form Design

**Sections:**
1. **Device Identity** — Room name, device name, ID
2. **Network** — NTP server, SFTP host, port, credentials
3. **Hardware** — GPIO pins, serial port
4. **Web Portal** — Enabled, port, password
5. **Advanced** — Debug logging, factory reset

**Validation:**
- Required fields marked with *
- Inline validation (e.g., "Port must be 1-65535")
- Preview changes before saving
- Atomic save (all or nothing)

**Save flow:**
1. User fills form
2. Click "Save and Restart"
3. Confirmation modal: "Device will restart. Continue?"
4. Server validates, writes config
5. Response: "Saved. Restarting in 5 seconds..."
6. Device restarts (admin re-login needed)

---

## 13. Testing Strategy

### 13.1 UI Testing

**Visual regression:**
- Capture screenshots of each state
- Compare against reference images
- Flag differences for review

**Usability testing:**
- 5-10 test users (students, staff)
- Task: Check in, check out, trigger error
- Observe confusion points, time to complete

**Accessibility testing:**
- Color blindness simulation (Coblis tool)
- Touch target size verification (manual measurement)
- Contrast ratio check (WebAIM tool)

### 13.2 Functional Testing

**Authorization scenarios:**
- Walk-in check-in (no booking)
- Booked check-in (on time)
- Booked check-in (early, should fail)
- Admin override (boot user, stay ON)
- Overtime session (past end time)
- Adjacent bookings (chain extends end time)

**Error scenarios:**
- Unregistered card
- Blocked time slot
- Reserved by another user (within grace period)
- Equipment busy
- Access list unavailable
- Time not synced

**Network scenarios:**
- WiFi disconnect during session (should continue)
- SFTP server unreachable (should retry)
- NTP server unreachable (should retry, eventually fail)

### 13.3 Stress Testing

**Long-running:**
- 7-day soak test (check for memory leaks)
- 100 card presentations in rapid succession
- Midnight rollover (automated time advance)

**Failure injection:**
- Kill WiFi during SFTP download (should retry)
- Corrupt NVS (should detect, factory reset)
- Remove card mid-scan (should timeout gracefully)

---

## 14. Future Enhancements

### 14.1 OTA Firmware Update

**Design:**
- Admin triggers via web portal "Update Firmware" page
- Device downloads from SFTP or HTTPS
- Verifies signature (future: code signing)
- Installs to inactive partition, switches
- Falls back to old firmware if boot fails

**UI during update:**
- Progress bar on display
- "Do not power off" warning
- Interlock stays in current state (don't disrupt active session)

### 14.2 Usage Analytics

**Collect (optional):**
- Peak usage hours (histogram)
- Average session length
- Rejection reasons (counts)
- Uptime statistics

**Privacy:**
- Aggregate only (no per-user tracking)
- No card IDs in analytics
- Stored locally, opt-in upload

**Dashboard:**
- Web portal shows graphs
- Admin can export CSV

### 14.3 Multi-Equipment Management

**Use case:** Lab has 10 devices, admin wants unified view

**Design:**
- Devices report to central server (MQTT or HTTPS)
- Admin portal shows all devices (status, last seen)
- Bulk configuration update
- Fleet-wide firmware rollout

**Out of scope for v1.**

---

## 15. Design Decisions Log

| Date | Decision | Rationale |
|------|----------|-----------|
| 2025-01-23 | Square display 480×480 | Match target hardware, requires new layout |
| 2025-01-23 | No continuous animations | Power budget, embedded system constraints |
| 2025-01-23 | Overtime keeps interlock ON | Match Python behavior, don't auto-cutoff |
| 2025-01-23 | Activity banner persistent on failure | Admin needs to see failures, not dismiss automatically |
| 2025-01-23 | Card feedback 2 seconds (success), 5 seconds (error) | Give user time to read, errors need longer |
| 2025-01-23 | Web portal self-signed TLS acceptable | Local network, no CA needed, avoid plaintext |
| 2025-01-23 | NVS encryption optional | Performance cost, enable for high-security deployments |
| 2025-01-23 | Logs contain card IDs | Required for audit trail, non-sensitive IDs |

---

## 16. Summary

**Design pillars:**
1. **Authorization fidelity** — Python logic ported exactly
2. **UI adaptation** — Square screen, simplified hierarchy
3. **Equipment safety** — Interlock state authoritative, failed writes block operation
4. **Error transparency** — Failures visible, recovery paths clear
5. **Admin empowerment** — Web portal for config, diagnostics via Settings

**Key design artifacts:**
- State machines (session, startup, background tasks)
- UI mockups (idle, running, overtime, error)
- Color palette (accessibility-compliant)
- Typography hierarchy (session time most prominent)
- Error message catalog (clear, actionable)

**Next steps:**
1. Review this design guide with stakeholders
2. Create high-fidelity mockups (Figma, Sketch)
3. Use as reference during implementation (see CODE_GUIDE.md)
4. Update design decisions log as architecture evolves

---

**End of Design Guide**
