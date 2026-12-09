# Kiosk mode operation and recovery

**Updated:** 2026-12-10. Experimental qualification work; the active queue is
[implementation status](IMPLEMENTATION_STATUS.md).

Kiosk firmware boots its compiled, approved app. Home, app switching, Quick
Settings, general Settings, local pairing/control and USB package installation
are blocked. Back stays within the app; the default kiosk Back action does
nothing. Physical app buttons remain available, but their system restart hold
is disabled. The board's electrical reset/power control remains a hardware reset.

A failed startup shows “Application unavailable / This device needs service”.
There are no public service or restart buttons. Native panic/watchdog resets
retry the same firmware target. If the fixed app closes or loses foreground,
an opaque screen covers the launcher and a one-second delayed restart retries
it. After three consecutive failures without a full healthy minute, startup
holds the service screen. A healthy minute clears the retry budget.

A physical cold reset/power cycle permits a fresh attempt. If the fault remains,
the same budget ends in restricted recovery again. A different firmware image
also starts a fresh budget. NVS storage failures fail closed. A normal software
reset preserves restricted state. Physical retry does not authenticate an
operator or expose maintenance controls.

The existing bootloader/OTA mechanisms handle CPU resets; this implementation
does not catch a native CPU exception and restart only its C++ object. The
one-second delay excludes firmware reboot and application startup time.
Restricted startup does not release network services or confirm pending OTA.
OTA rollback, brownout, early initialization failures and S3 recovery rendering
still require qualification; this is not a production recovery guarantee.

## Development fault fixtures

`CRYSTAL_KIOSK_FAILURE_TEST` is a CMake cache value, default `none`:

- `missing`: omit the selected target during startup lookup.
- `start`: register a fixture whose real `onCreate()` fails.
- `stop`: stop the fixed app once after each boot, exercising bounded restarts.
- `panic`: abort from an LVGL timer after each successful boot.

These fixtures are accepted only in a Kiosk build. Use isolated directories,
retain matching ELF/logs, and restore a normal image after testing.
`tools/build_profile.py` always resets this value to `none`, including reused
directories. It does not flash a device.

No card reader wiring/software migration is part of this dual-mode increment.
