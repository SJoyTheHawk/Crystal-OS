# GPIO2 restart button

**Status: Pending hardware testing.** Implementation, automated tests and the
P4 build are complete. This GPIO2 image has not been flashed; physical button
behavior, animation and time retention through this path remain unverified.

Connect a normally open momentary switch between P3 pin 7 (GPIO2) and P3 pin 4
(GND). These are connector pin numbers from the supplied main-board schematic.
The P4 firmware enables GPIO2 as an input with its internal pull-up: released
is high and pressed is low. This is a separate switch, not the onboard BOOT
button or KEY1/ESP_EN. Ethernet retains GPIO35 and its existing configuration.

A debounced press wakes the display and replaces the ordinary home pill with
a solid red pill and black border. It shrinks horizontally toward its centre
over five seconds. Release before expiry cancels and restores the original
pill at full size; if the virtual keyboard is open, no ordinary pill appears.
The countdown is visible over the keyboard and dialogs without taking touch
input. Opening or closing the keyboard mid-countdown respects the same rule.

The GPIO task samples every 10 ms, qualifies a press for 30 ms, then times a
full five seconds using the monotonic clock. Every observed release cancels
before commitment. At expiry the shell hides the pill, then invokes
`esp_restart()` on the following UI timer tick, using the existing backlight
blanking shutdown handler. The UI timer runs every 20 ms; actual visual and
restart scheduling also depends on UI responsiveness. This is not a hardware
recovery button for a hung UI. A release after commitment does not cancel.

Holding the switch through reboot cannot start another countdown until it has
been stably released and pressed again. A hold counts as display activity,
preventing the idle dim/off timeout during the countdown. The S3's existing
GPIO0 handler remains unchanged. No Ethernet or RTC settings are modified.

## Validation — November 22, 2026

- Signed P4 `idf.py build`: passed.
- `python3 tools/test_restart_hold.py`: passed under ASan/UBSan using production
  hold logic and shell callbacks with GPIO/time/LVGL doubles. Covers debounce,
  short/repeated presses, release just before or at expiry, irregular sampling,
  timestamp wrap, startup-held protection, pill sizing, keyboard restoration,
  keeping the display active and hiding before restart.
- `python3 tools/test_crystal_time.py`: P4/S3 regression checks passed.
- `git diff --check`: passed.
- No connected USB serial device was found, so this image has not been flashed
  and the button/animation have not been verified on hardware.

## Pending device tests

- [ ] App-flash the image after connecting the P4 and wiring the GPIO2 switch.
- [ ] Release early: countdown cancels and the original pill returns.
- [ ] Hold five seconds: pill disappears before the dark software restart.
- [ ] Verify time retention through this GPIO2-triggered restart.
- [ ] Continue holding through reboot: no repeated restart.
- [ ] Cancel with the keyboard open: the original pill stays hidden.
- [ ] Open/close the keyboard during a hold: countdown remains visible.
- [ ] Start with a dimmed/off display: button wakes it for the countdown.
- [ ] Confirm wired Ethernet remains usable.
