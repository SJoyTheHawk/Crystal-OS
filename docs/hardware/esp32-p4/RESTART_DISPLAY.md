# P4 display during software restart

On November 21, 2026, the user reported a full-screen teal frame during
software Restart. The restart action calls `esp_restart()` directly. Previously
the P4 board adapter registered no display shutdown handler, leaving the
backlight enabled as display scanout stopped. That is a plausible source of
the visible frame; its exact pixel-generation mechanism has not been measured.

The P4 adapter now registers a shutdown handler when brightness initialization
succeeds. It stops the backlight PWM at idle zero, waits 1 ms for the update,
and holds GPIO26 through software reset. The Waveshare board metadata sets
`output_invert: true`, so idle zero drives the physical pin high (off). On
startup it configures duty zero before releasing the hold. The existing first
frame sequence then restores the user's brightness. No LVGL lock or drawing
is needed during shutdown, including when Restart originates in an LVGL callback.

This change applies to the P4 board adapter and does not change RTC retention,
brightness preferences, or the S3 display path. Visual acceptance requires
checking Settings → Restart on the device: the display should go dark and
return to the boot screen without a teal flash, then retain the chosen
brightness and time. Repeat at low and high brightness. Physical Reset and
power interruption bypass software shutdown handlers and are separate cases.

Validation on November 21, 2026: the signed P4 application built successfully
and `idf.py -p /dev/cu.usbmodem5C930124901 app-flash` completed with hash
verification. A serial boot check reached the boot-screen first frame at
672 ms and the application first-frame baseline at 1368 ms. It logged
backlight duty zero followed by the saved 17% setting, with no shutdown
registration or hold-release error. This verifies startup; the disappearance
of the teal frame during a software restart still needs visual confirmation.
