# P4 RTC and time retention

Investigation and build checks: November 21, 2026 (Asia/Shanghai).
The user subsequently confirmed that time is lost after Reset/restart while
USB remains connected, and that the attached cell is marked CR2032. Its
measured voltage and the exact reset source have not been established.

## Factory reference and cause

The factory project supplied as reference is
[`examples/factory/CMakeLists.txt`](../../../reference/ESP32-P4-WIFI6-Touch-LCD-4B-main/examples/factory/CMakeLists.txt).
Its [Settings implementation](../../../reference/ESP32-P4-WIFI6-Touch-LCD-4B-main/examples/factory/components/Settings/Settings.cpp)
starts SNTP after Wi-Fi gets an address and uses the native POSIX system clock.
It contains no external RTC calendar driver or demonstrated VBAT power-loss
recovery. Its successful network time synchronization does not validate battery
retention.

The accompanying [main-board schematic](../../../reference/ESP32-P4-WIFI6-Touch-LCD-4B-main/hardware/schematic/ESP32-P4-WIFI6-Touch-LCD-4B-Schematic.pdf)
routes the RTC battery header H3 through `ESP_VBAT` to the P4's VBAT pin 102.
This board has no PCF85063 calendar IC. Crystal's HAL nevertheless selected the
S3's PCF85063 driver at I2C address `0x51` for P4 too. Boot failed to recognize
retained native time, manual setup reported failure after setting only the
system clock, and SNTP logged an RTC-write success without checking the result.

## Firmware correction

- P4 selects a native RTC adapter using ESP-IDF's `time()`/`settimeofday()`;
  S3 continues to select its PCF85063 adapter.
- Startup loads the saved timezone and accepts a plausible retained system
  epoch before reading an external calendar. It marks the OS clock ready for
  apps without requiring a network connection. It preserves subseconds and
  avoids converting a retained instant through an ambiguous DST local time.
- An unset clock still requires SNTP or manual setup. No last-saved flash
  timestamp is presented as elapsed, current time.
- SNTP distinguishes a successful RTC update from a failed one in its log.
- The P4 defaults explicitly select RTC plus high-resolution timekeeping
  (`CONFIG_LIBC_TIME_SYSCALL_USE_RTC_HRT=y`). The local build already used this
  setting; the change records the requirement for future configurations.

## What can retain time

| Event | Expected behavior and limits |
| --- | --- |
| Software restart with the RTC domain powered | IDF can retain the native epoch; Crystal now recognizes it immediately. |
| Hardware RESET/EN or a reset that clears the RTC domain | USB being connected does not guarantee retention. Check the boot reset reason; a power-on reset clears the native RTC. |
| Cold boot without retained RTC state | Clock remains unset until SNTP or manual setup. |
| USB unplugged while running, with a battery attached | Not established by this change. The current build has `CONFIG_ESP_VBAT_INIT_AUTO` disabled, and no automatic power-loss handover is implemented. |

ESP-IDF's [system time documentation](https://docs.espressif.com/projects/esp-idf/en/stable/esp32p4/api-reference/system/system_time.html)
describes RTC retention across resets except power-on resets. Its
[VBAT example](https://github.com/espressif/esp-idf/tree/master/examples/lowpower/vbat)
uses an explicitly configured deep-sleep transition to battery power. Enabling
VBAT initialization alone is not evidence that removing USB from a running
board will preserve time. There is also an
[open upstream report for rev1.3](https://github.com/espressif/esp-idf/issues/18988)
of RTC loss through main-supply removal, including with VBAT configured.
That report is a qualification concern, not proof of this board's failure mode.

## Confirmed CR2032 and battery-header circuit

[Waveshare specifies rechargeable RTC batteries for this header](https://docs.waveshare.com/ESP32-P4-WIFI6-Touch-LCD-4B).
The user has confirmed a CR2032, which is a non-rechargeable primary lithium
cell ([manufacturer reference](https://industrial.panasonic.com/cdbs/www-data/pdf/AAA4000/AAA4000COL44.pdf)).
Power off the board and disconnect that cell before powering the board again.
Use a rechargeable RTC battery explicitly compatible with this board's
voltage, charging circuit, connector and polarity. Size alone does not
establish compatibility with another 2032 cell chemistry.

The factory main-board schematic's `RTC BAT` block shows `ESP_3V3` feeding
`ESP_VBAT` through D1 (B5819WS), with H3 pin 1 connected directly to
`ESP_VBAT` and H3 pin 2 to GND. Thus the supplied schematic provides a path
from the powered 3.3 V rail toward the attached cell, outside software control.
Disabling the SoC's internal charger does not isolate the header from that
external diode path or establish CR2032 compatibility. Charging current and
the assembled board's actual behavior have not been measured.

This change does not enable battery charging or modify SDK power-management
registers. The USB/reset symptom must be tested separately with the RTC cell
disconnected: a software restart that preserves the RTC domain should use
retained time, whereas a reset that clears that domain cannot be repaired by
merely recognizing retained time. The battery type alone does not establish
the cause of the reported reset behavior.

## Validation and remaining device checks

`python3 tools/test_crystal_time.py` passes with the production RTC adapters and
core time functions for P4 and S3 under ASan/UBSan. It checks retained/cold startup,
clock readiness, timezone/DST overlap, manual setting and restart, external
calendar reads/writes, oscillator-stop rejection, SNTP timer correction and
failed RTC writes. It uses clock and I2C doubles; the host clock is never set.

The signed root P4 `idf.py build` passes. The user confirmed removal of the
CR2032 and authorized `idf.py app-flash`. App-only flashing on the connected
rev1.3 P4 completed with hash verification on November 21, 2026. The diagnostic
image adds a shutdown log of the epoch/readiness and a boot log of reset reason
and epoch; it does not alter time-retention or battery power settings.

Diagnostic application SHA-256:
`a0c1adc57d007318a12c72e845c8ab8d22270caaeec82e409151aeb30120e320`.
Running ELF identifier: `8549625c8...`. Captured boot evidence:

```text
I (2402) crystal_boot: Boot clock: reset=Power on (1) epoch=0.080470
W (2402) crystal_core: RTC unavailable or unset; waiting for SNTP
I (3860) crystal_boot: first-frame baseline: 1476 ms
```

This capture followed the flashing tool's hard reset and serial-port opening;
it is not evidence of a Settings-triggered software restart. An earlier capture
of the corrected image showed SNTP synchronization at 85998 ms after boot.
On November 21, 2026, the user confirmed that the on-screen Restart button
preserves time, while pressing the physical Reset button loses it. This
resolves the earlier ambiguous report that all reboots lose time. The serial
capture also contains a subsequent boot with `reset=Power on (1)` and
`epoch=0.080539`, followed by `RTC unavailable or unset`. That is consistent
with the physical-reset symptom: USB power alone does not prevent a reset
from clearing the native RTC. The capture does not include a paired software
shutdown/boot trace, so software-restart success is user-observed rather than
independently verified with network synchronization disabled.

The serial capture ended when the device disconnected from the serial port.
No further firmware change is made for this distinction: a cleared RTC cannot
provide the lost epoch to the startup code. After that reset, network time or
manual setting is required in the current configuration.

Battery-backed retention remains unverified; this test used the disconnected
CR2032. A separate battery test must record a board-compatible rechargeable
battery's type/voltage, the power transition used, and the elapsed interval
with main power absent. Software-restart success does not qualify battery
handover or retention across physical Reset.
