# GPIO2 restart button

**Status: Partially tested on hardware.** The button-listener firmware was
app-flashed on November 22, 2026. It booted to the first frame and reported
the GPIO2 restart task ready. Physical presses on the five P3 GPIOs, listener
delivery inside an installed Lua app, and the restart animation remain to be
checked on the device.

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

- [x] App-flash the button-listener image to the P4.
- [x] Verify boot to first frame and GPIO2 restart-task initialization over UART.
- [ ] Connect test switches from GPIO3/4/5/21 to GND and exercise app callbacks.
- [ ] Verify GPIO2 short press reaches the foreground app and 5-second hold restarts.
- [ ] Release early: countdown cancels and the original pill returns.
- [ ] Hold five seconds: pill disappears before the dark software restart.
- [ ] Verify time retention through this GPIO2-triggered restart.
- [ ] Continue holding through reboot: no repeated restart.
- [ ] Cancel with the keyboard open: the original pill stays hidden.
- [ ] Open/close the keyboard during a hold: countdown remains visible.
- [ ] Start with a dimmed/off display: button wakes it for the countdown.
- [ ] Confirm wired Ethernet remains usable.

## App button listeners — November 22, 2026

P3's GPIO2, GPIO3, GPIO4, GPIO5 and GPIO21 inputs are available to foreground
native and Lua apps under their GPIO names. They use active-low inputs and
internal pull-ups. GPIO2 also retains the five-second system restart. The
other listed GPIOs are independently usable by the app. See
[the app ABI](../../../APPLICATION_ABI.md#physical-buttons) for event details.

**Status: Pending physical input tests.** The host recognizer/router/Lua checks
and signed P4 build pass. The image is app-flashed and boots, but no external
switch presses have yet been checked through an installed Lua app.

- [ ] Short press produces exactly one click despite contact bounce.
- [ ] Release after 800 ms but before restart: long_press, no click.
- [ ] Switch apps while holding: cancel outgoing interaction; no leftover
      release or click reaches the next app.
- [ ] Quick Settings/system dialogs block the covered app; its own keyboard
      still permits foreground button delivery.
- [ ] Register/remove listeners and close/reopen without stale callbacks.
- [ ] Five-second hold preserves the pill/restart sequence without an app
      click or long_press firing for that gesture.
