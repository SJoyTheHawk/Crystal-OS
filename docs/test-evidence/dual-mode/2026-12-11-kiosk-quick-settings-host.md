# Kiosk Quick Settings and admin access host evidence

**Date:** 2026-12-11
**Scope:** Phase 4a kiosk Quick Settings and administrator session

## Verified

- `tools/test_kiosk_admin_auth.py`: production PBKDF2-HMAC-SHA256 matches
  Python `hashlib`; provisioning/reset tokens are single-use; PIN changes,
  storage errors, five-failure lockout and its 60-second boundary pass.
- `tools/test_kiosk_admin_session.py`: RAM-only session and exact three-minute
  boundary pass. Production LVGL callbacks on both display sizes pass activity
  refresh, focused-field timeout, settings/page close, sign-out, panel close,
  restart-confirmation expiry, sleep and app-failure teardown.
- `tools/test_kiosk_quick_settings.py`: actual production kiosk gesture code
  opens and settles the panel against LVGL at 480x480 and 720x720. It contains
  two sliders and one Admin access tile; PIN keypad, masked dots, backspace,
  lockout countdown, unlock banner and restricted-page content pass.
  No Wi-Fi tile, gear, Personal Settings or management controls are exposed.
- `tools/test_kiosk_control.py`: production guards reject LAN pairing/worker,
  USB installer, Personal Settings, Developer Tools, launch, uninstall and
  clear-data, with an actual production admin session inactive and active.
- ESP32-P4 Kiosk/Clock firmware compiles and links; resulting image:
  `/private/tmp/crystal-admin-p4-kiosk-build/crystal_os.bin`.
- The administrator task uses the board's configured primary console. On
  UART it explicitly routes RX and installs buffered input if needed; it
  does not change Personal console configuration.
- ESP32-P4 Personal and ESP32-S3 Kiosk/Clock firmware builds pass.
- P4 was flashed with the Kiosk image. Its serial log confirmed the
  Kiosk profile, serial-only setup-token output, Clock startup and the
  administrator console ready message. The token is redacted from the capture.
- After reconnection, macOS identified the service connector as a CH343
  USB-to-UART bridge. A trial primary-USB-Serial/JTAG image could not use that
  connection, so the board's UART console was restored. The final UART image
  was flashed with hash verification; Clock startup and the console ready
  message were confirmed, and `admin status` returned
  `Administrator PIN provisioned=0` through the bridge. No PIN was provisioned.

- Existing shell restore/management, Wi-Fi page, kiosk startup/recovery,
  physical-button policy, power policy and profile-metadata host tests pass.
- Synthetic LVGL previews were visually inspected for both display sizes;
  these are host-rendered fixtures, not physical P4 screen captures.

## Open checks at the 2026-12-11 checkpoint

The current P4 image and bidirectional administrator UART console are verified.
PIN provisioning awaits an operator-chosen six-digit PIN.

P4 touch acceptance (PIN entry, wrong-PIN lockout, unlock banner, sign-out,
timeout and page/panel close), authenticated escape-path checks, S3 device
checks, and the broader Phase 4 USB/physical-input qualification remain open.

## PIN dialog visual revision

The dialog now uses a rounded dark card, six geometric 20/24 px masked
indicators, larger keypad labels, and backspace/checkmark action icons.
The digit-entry reference was Apple's Human Interface Guidelines:
https://developer.apple.com/design/human-interface-guidelines/digit-entry-views

A direct backdrop click dismisses through `admin_pin_close()`, clearing the
entered digits, modal flag and countdown timer. Bubbled clicks from inside
the card do not dismiss it. Dismissing and reopening preserves lockout.

Both real-LVGL host UI and session suites pass at 480 and 720 pixels with
ASan/UBSan. Added regression checks cover dot fill state, icon backspace,
inside/backdrop clicks, close-button cleanup and lockout across reopening.
Host previews at `/private/tmp/crystal-pin-redesign/` were visually inspected;
they are synthetic renders, not device screen captures.

The revised firmware rebuilt successfully for ESP32-P4 Kiosk/Clock, was flashed,
and booted the fixed Clock app. The UART console again reported
`Administrator PIN provisioned=0`; setup-token output was redacted from the
captured log. This confirms boot and console operation, not touchscreen
acceptance.

## 2026-12-12 accepted UI follow-up

- The user reported PIN setup/access working after the UART fix and accepted
  the latest PIN and Quick Settings UI. The earlier unprovisioned status above
  describes the initial checkpoint, not the current device state.
- The locked panel stays compact with Admin access, brightness and volume.
  Unlock returns to the panel and expands it; the same Admin access tile
  becomes Sign out. Wi-Fi uses Personal mode's icon and connection text;
  Energy Saving, Settings and Auto Dimming share its icon-only rendering.
- The sixth PIN digit submits automatically and the checkmark remains.
  Attempts remaining are hidden until the first failure. Direct backdrop
  clicks and the enlarged close button dismiss the dialog.
- Closing Quick Settings or Settings preserves the session and banner. Host
  tests cover three-minute idle and absolute 30-minute expiry, including
  activity, dialogs, text input, sleep and app-failure teardown.
- The latest real-LVGL Quick Settings and session suites passed for both
  display sizes with ASan/UBSan. The P4 Kiosk/Clock build passed; application
  flash at `0x30000` wrote 4,395,008 bytes and verified its hash. This image
  received the user's UI acceptance; previews are still synthetic host renders.
- Hardware lockout/session boundaries, authenticated escape-path checks, S3
  checks and native USB qualification remain open. Next increment: expand
  administrator Settings using more existing Personal-mode options.
