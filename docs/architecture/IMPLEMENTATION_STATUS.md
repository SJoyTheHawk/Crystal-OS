# Dual-Mode and Card Reader Implementation Status

**Updated:** 2026-12-12
**Active plan:** [DUAL_MODE_REVISED_PLAN.md](DUAL_MODE_REVISED_PLAN.md)

## Current priority

The 0.18.0 dual-mode checkpoint is committed and tagged. Finish Phase 4
qualification before further card-reader work. P4 Kiosk Home/card-switch
restrictions and Clock app controls are user-confirmed. After the verified
Personal reflash, the user confirmed left/right card swipes, Home pill and
Quick Settings work. P4 GPIO2 short/at-least-six-second presses caused no
system action, and touchscreen controls remained usable (user-confirmed).
Native USB, other physical inputs and S3 checks remain open. Kiosk Quick
Settings now exposes brightness and volume publicly, with PIN-gated admin
configuration. P4 Kiosk/Personal and S3 Kiosk profile builds and host tests
pass. The user accepted the P4 PIN and Quick Settings UI on 2026-12-12;
hardware lockout/session boundaries, authenticated escape-path checks and S3
device qualification remain open. Credential and session parameters were
user-confirmed on 2026-12-11. Administrator Settings now uses Personal mode's
existing pages, with Manage Apps and Developer Tools omitted in kiosk mode.
Quick Settings is blocked while Settings or its subpages are open. All other
options remain, including Check for Updates; separate update feeds and
board/mode/app compatibility validation are deferred to the next increment. See the [override handoff](../test-evidence/dual-mode/2026-12-12-personal-settings-override.md).
Rotation and night mode are deferred.
The existing host-only reader parser is retained; further
reader software and UART integration are deferred.

Latest device state (2026-12-12): P4 Clock Kiosk with the accepted Quick
Settings revision flashed at `0x30000`; the 4,395,008-byte application write
was hash-verified. Administrator commands work through the CH343 UART bridge
after buffered reception was added. The user reported PIN setup/access working
and accepted the updated UI. The connected GPIO2 switch passed the earlier
user-observed kiosk short/long-press restriction check. Native USB and timed
authentication/session checks remain hardware qualification work.

## Dual-mode recovery increment

- Added persistent kiosk boot-failure accounting tied to the firmware ELF hash.
  Three consecutive panic/watchdog/foreground-loss failures before a full minute
  of healthy operation hold restricted recovery. A healthy minute clears the
  budget. This is a consecutive-unhealthy-attempt policy, not a rolling 60-second
  wall-clock window; wall time can be unavailable before SNTP.
- A failed app startup now holds an opaque service screen instead of aborting
  indefinitely. The screen exposes no launcher, Settings, manual restart, pairing
  or management action. Background services/OTA confirmation are not released
  when startup is restricted.
- Runtime app close/pause is covered in the same Brookesia event; the device
  restarts after one second. The firmware/reboot interval adds to actual time
  before the app becomes usable. Native CPU faults use the existing ESP-IDF
  panic/watchdog reboot mechanism.
- Cold/operator reset or replacement firmware starts a fresh attempt budget.
  Ordinary software reboot preserves a held recovery state. A physical reset is
  a retry opportunity, not authenticated maintenance access.
- Disabled system restart holds in Kiosk on S3/P4 while preserving app button
  delivery. Personal mode retains its original restart behavior.
- Normal profile builds explicitly reset `CRYSTAL_KIOSK_FAILURE_TEST=none` so a
  reused fault-test build directory cannot silently retain injection.

### Current P4 device evidence

Application-only flashes use the existing `0x30000` OTA slot and preserve the
bootloader, partition table, NVS, Wi-Fi credentials and app-storage partitions.
The connected USB port identifies as a CH343 serial bridge, not native USB
Serial/JTAG; direct native USB package-installer negative testing remains open.

- Earlier skeleton image booted `card_reader` as active card 1/1; that image is
  being replaced with Clock for dual-mode qualification.
- Forced Clock STOP: three one-second delayed restarts, then boot log
  `failures=3/3 restricted=1`; no further app launch.
- Real app `onCreate()` failure: shell reports failed card launch and holds
  restricted recovery without repeated resets. User confirmed the physical
  “Application unavailable / This device needs service” screen with no controls.
- Panic-reset fixture: three CPU aborts counted across boots; fourth boot
  holds `failures=3/3 restricted=1` without relaunching the app.
- Final normal Clock image restored with `CRYSTAL_KIOSK_FAILURE_TEST=none`;
  first-frame milestone 1,061 ms and a full healthy minute clears the retry
  budget. Flash hashes verified. This recovery test ended on normal Clock kiosk; the later Personal
  regression reflash supersedes that device state.
- Sanitized logs: [P4 recovery evidence](../test-evidence/dual-mode/2026-12-10-p4-recovery.txt).
- Current P4/S3 Clock kiosk and P4 Personal firmware builds pass.
  Personal native-app/launcher/Quick Settings host rendering passes. User
  confirms Home-pill and card-switch swipes are disabled on the P4 Clock kiosk,
  while Clock app buttons work. Personal card swipes, Home pill and Quick
  Settings are now user-confirmed after reflash. Detailed Settings-page
  navigation, remaining physical inputs, native USB, S3, maintenance and OTA
  qualification remain open. See the [Phase 4 evidence](../test-evidence/dual-mode/2026-12-10-phase4-verification.md).

### Host verification

- `test_kiosk_recovery.py`: crash budget, healthy-minute boundary, fault versus
  ordinary reset, cold reset and replacement-image behavior pass.
- `test_kiosk_buttons.py`: production S3/P4 button task follows Personal/Kiosk
  hold policy in all four combinations.
- `test_kiosk_startup.py`, `test_buttons.py`, `test_restart_hold.py`,
  `test_build_profile.py`, `test_shell_control_launch.py`, `test_backend_idle.py`
  and `test_control_app_actions.py` pass.
- `test_kiosk_control.py`: production kiosk LAN/pairing enable, USB installer,
  Settings and management entry points reject access with no service calls.

### Card reader parser increment

- Added `CardFrameParser` for newline frames beginning `c=` with a two-digit
  XOR checksum over the prefix and card ID. It rejects malformed, oversized,
  non-ASCII, empty-ID and `-1` error frames, ignores unrelated serial chatter,
  and accepts CRLF framing.
- Duplicate suppression tracks only the most recently accepted ID for 10,000
  monotonic milliseconds. Suppressed reads do not extend the window. Frame
  storage is cleared after each line, and the parser does not log IDs.
- `python3 tools/test_card_reader_parser.py`: PASS for known checksum vectors,
  split-byte input, lower-case checksum, CRLF/whitespace, invalid frames,
  duplicate boundaries, A-B-A ordering and oversized-line recovery.
- ESP32-P4 `card_reader` Kiosk profile rebuild passes with the parser linked;
  this profile was not flashed, and no serial transport is enabled.
- UART setup, GPIO selection and device integration remain deferred until the
  external reader is connected and its wiring is confirmed.

## First increment (earlier record)

| Area | Implementation | Verification |
| --- | --- | --- |
| Phase 1.1 kiosk auto-start | Existing fixed-app startup retained; shell checks the configured single-app ID, propagates failed starts and preserves Personal saved-card state | Host startup checks pass in Personal and Kiosk modes; current P4/S3 card reader firmware builds pass |
| Phase 1.2 Home | Existing kiosk guard retained | Earlier P4 touch result recorded in system architecture; no fresh device test |
| Phase 1.3 Back | Existing base-class kiosk guard retained | Reader LVGL/Brookesia lifecycle test passes; physical input checks open |
| Phase 4 Settings/control | Existing public Settings, Quick Settings and developer-management guards retained | P4 Home/card-switch swipes and Clock buttons user-confirmed; LAN check passes; USB, Personal regression and full qualification remain open |
| Phase 5.1 card reader structure | `crystal_card_reader` component and `CardReaderApp` lifecycle; compiled `card_reader` factory selectable on S3/P4 | Host lifecycle and P4/S3 builds pass; P4 skeleton boot observed |
| Documentation | Planning, status, audit, dual-mode and reader guides grouped under `docs/architecture` | Index and incoming links updated |

The handoff's claim that runtime auto-start is missing was stale. The current
system architecture/code guide introductions contain implementation evidence;
only their restored original sections should be treated as historical examples.
Their phase numbers differ from the revised plan.

## Verification for this increment

- `python3 tools/test_kiosk_startup.py`: PASS; fixed-app catalog guards, saved
  selection isolation, initial start failure and Personal fallback behavior.
- `python3 tools/test_crystal_registry.py`: PASS in Personal/Kiosk modes.
- `python3 tools/test_shell_control_launch.py`: PASS; Personal app selection,
  Settings return target, clear-data failures and removal bookkeeping.
- `python3 tools/test_build_profile.py`: PASS; deployment metadata and image hash.
- `python3 tools/test_card_reader_lifecycle.py`: PASS; three start/Back/stop cycles
  with the real app, CrystalApp, LVGL and Brookesia; clean teardown each time.
  Its baseline capture run also checks Personal Clock/Weather/Calculator rendering.
- Isolated P4 and S3 card reader firmware builds: PASS.
  Artifacts: `.cache/card-reader-p4-build/` and `.cache/card-reader-s3-build/`.
  Each contains `crystal_os.bin`, `crystal_os.elf` and `deployment.json`; both
  manifests select `card_reader` and match their image SHA-256. P4 symbol
  inspection confirms CardReaderApp is present and the other native app
  classes are absent from the firmware.

No device was flashed during the first increment; current P4 checks are recorded above. Earlier P4 Clock boot/touch/LAN
observations remain attributed to the [previous evidence](DUAL_MODE_SYSTEM_ARCHITECTURE.md).
Physical startup/failure tests and kiosk qualification are still required.

## Next work

1. Continue dual-mode qualification: Personal hardware regression, native USB
   rejection, S3 hardware checks and recovery/OTA failure tests.
2. Define authenticated maintenance, credential/update ownership and release
   qualification. Recovery does not add a public Settings or admin portal.
3. Keep UART integration off until the external reader is attached and serial
   wiring is confirmed; then add and test the ESP-IDF UART adapter around the
   host-tested parser.

## Current policy and open decisions

| Topic | Current state |
| --- | --- |
| Home | Disabled by existing kiosk policy; forwarding to app Back would be a change |
| General Settings | Personal overlay blocked in kiosk; authenticated kiosk subset is implemented through its own shell page |
| Card reader transfer | SFTP versus HTTPS remains open |
| Reader wiring | Hardware pin assignments remain open |
| Admin access | Implemented: PBKDF2 PIN, serial provisioning/reset, five-failure lockout, RAM session, 3-minute timeout, restricted settings and persistent banner; P4/S3 device acceptance remains open |

See the [architecture index](README.md) and [quick start](QUICK_START_FOR_IMPLEMENTATION.md)
for the complete document set and isolated build commands.
