# Phase 4 verification — 2026-12-10

Scope: P4 revision 1.3, Clock Kiosk profile, and Personal-mode regression.
Application-only flashes used OTA slot offset `0x30000`; flash hashes verified.
The external reader was not connected or used.

## Host checks

PASS: `test_kiosk_control.py`, `test_kiosk_buttons.py`,
`test_kiosk_startup.py`, `test_kiosk_recovery.py`,
`test_shell_control_launch.py`, `test_restart_hold.py`, `test_buttons.py`,
`test_crystal_registry.py`, and `test_build_profile.py`.

The kiosk control tests confirm Settings entry functions, LAN/pairing enable,
USB installer startup, and management actions are rejected in the Kiosk build.
The button-policy tests confirm system restart hold is disabled in Kiosk while
Personal mode preserves the restart action. These are host checks, not physical
input-path tests.

## P4 Personal boot regression

- Built the current P4 Personal profile as firmware version `0.18.0`.
- Flashed only the app slot and verified its write hash.
- Serial boot showed Personal reset-button handling enabled, five native apps
  installed, Clock started as active card `2/5`, and the Personal USB developer
  transport initialized.
- The initial report said no gestures worked. Image/test timing was ambiguous;
  this is not evidence of a confirmed Personal firmware regression.
- Reflashed Personal, verified the write hash, and then received explicit user
  confirmation: left/right card swipes, Quick Settings and Home pill all work.
  No firmware fix was required. Detailed Settings-page navigation was not
  separately reported and remains an explicit follow-up.
- At the start of the 2026-12-11 follow-up, the last flashed image is Personal.

## Remaining Phase 4 checks

- User previously confirmed P4 Clock Kiosk Home-pill/card-switch swipes are
  disabled and Clock controls work. Earlier P4 Quick Settings and LAN checks
  are recorded in the architecture status.
- Direct native USB installer probing is unavailable through the connected
  CH343 USB-to-UART console; the native USB transport needs an appropriate
  connection and device endpoint.
- ESP32-S3 hardware is not connected, so S3 touchscreen and device-entry-path
  checks remain open.
- Personal card-switch, Home and Quick Settings touchscreen regression: PASS
  (user-confirmed). Detailed Settings-page navigation remains unverified.
- P4 Clock Kiosk GPIO2 short/long-press restriction check: PASS (user-confirmed;
  see follow-up below). Native USB is the next hardware check.

## 2026-12-11 follow-up

- Recorded the successful user-confirmed Personal gestures; no code change.
- Reran `test_kiosk_buttons.py` (all four board/profile combinations) and
  `test_kiosk_control.py`: PASS. Documentation whitespace check passes.
- Restored `.cache/release-v0.18.0-p4-clock/crystal_os.bin` at `0x30000`:
  esptool identified P4 revision 1.3, wrote 4,329,472 bytes, verified the hash
  and issued a hardware reset. This is the latest flashed image: Clock Kiosk.
- User confirmed the separate GPIO2 switch is connected. Pressing it triggered
  no visible system action; the user explicitly confirmed a hold of at least
  six seconds. Touchscreen controls worked normally after release. P4 kiosk
  short/long-press system-restriction check: PASS (user observation).
- This confirms the observed kiosk restriction, not electrical event delivery
  to the app or qualification of the other P3 inputs. Hardware RESET/EN is
  distinct and can reset the MCU by design.
- Native USB installer negative testing remains open: only the existing
  `/dev/cu.usbmodem5C930124901` serial endpoint is currently enumerated.

### Connected USB interface inspection

After the user confirmed the device was connected, inspected macOS IOUSB and
pyserial enumeration. The board exposes only `USB Single Serial`, VID:PID
`1a86:55d3`, at `/dev/cu.usbmodem5C930124901` (the serial bridge). No native
ESP32 USB Serial/JTAG device is enumerated. The other USB device is a display
adapter. This does not prove native installer rejection; the hardware test is
blocked on exposing the native interface to the Mac.

Source inspection confirms the installer uses `usb_serial_jtag_read_bytes`,
not UART console input, and kiosk startup returns before installing its driver
or task. Reran `python3 tools/test_kiosk_control.py`: PASS. No package upload,
firmware change or reflash was performed for this inspection.

### UART reconnection and OTG clarification

The board's exposed high-speed OTG connector is not the USB Serial/JTAG
transport used by `crystal_control`. Connecting OTG did not enumerate a board
device on the Mac; this is not a successful installer rejection test. Adding
an OTG transport is separate implementation work, not required to preserve
the current kiosk restriction.

After reconnection, pyserial again identified the CH343 bridge at
`/dev/cu.usbmodem5C930124901`, VID:PID `1a86:55d3`. An eight-second read opened
successfully and received 1,250 bytes with no deliberate reset, upload or
flash. No boot/mode markers were captured in that interval, so this read
confirms UART connectivity, not a fresh boot/profile verification. The last
verified flash remains v0.18.0 Clock Kiosk.
