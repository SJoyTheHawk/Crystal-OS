# P4.4 optimization work record

Date: 2026-11-20 (Asia/Hong_Kong).
Primary roadmap: [detailed v2 migration plan](CRYSTAL_OS_V2_P4_MIGRATION_PLAN.md).
Status: first optimization implemented, host/build validated, and Clock/Weather
functional checks accepted by the user. Sustained stability, measured device
performance, and remaining P4.4 qualification are still open.

## Execution gates

1. P4.4A: qualify existing features and establish repeatable measurements for
   packages/signatures, persistence, OTA, network recovery, Phase 17 Lua,
   frame timing, memory, and soak.
2. P4.4B: optimize measured work, rerun affected functional checks, then repeat
   device workloads before accepting hardware performance claims. Low-risk
   host-measurable improvements can be developed while P4.4A remains open.
3. P4.5: introduce new capabilities after applicable qualification gates pass.

Keep hardware work numbered P4.x. The separate platform roadmap's Phase 18+
app-update work must not be conflated with camera/video milestones.

## Increment 1: change-only Clock label updates

The Clock UI polls every 200 ms. Its clock, date, countdown, countdown status,
stopwatch, and stopwatch status previously called lv_label_set_text on every
poll. LVGL 8 invalidates the label and reallocates its string even when the
contents have not changed.

The app now compares each current label value before assigning it. This keeps
the existing polling cadence and immediate action-driven refreshes. It adds
no cached timestamps, so time corrections, format changes, state transitions,
and recreated labels still refresh from current state. The optimization is
shared by P4 and S3. Hardware settings and rendering buffers are unchanged.

### Reproducible host comparison

Baseline: Git commit 36764f1 (Clock before this increment). Run from repo root:

```bash
python3 tools/test_clock_redraw.py --baseline-ref 36764f1
python3 tools/test_clock_redraw.py
```

The harness compiles the production formatting/refresh methods against real
LVGL with deterministic time and timer-service fixtures. AddressSanitizer and
UndefinedBehaviorSanitizer cover the harness and LVGL. It presents all six
labels in a simple fixture layout; it is not a full-app or device benchmark.

Results were identical for the 480px and 720px fixture displays:

| Workload: 50 refresh calls | Before | After |
| --- | ---: | ---: |
| Fixed-time redraw callbacks | 50 | 0 |
| Fixed-time rendered pixels | 723,200 | 0 |
| Clock advances once per five polls: redraw callbacks | 50 | 10 |
| Clock advances once per five polls: rendered pixels | 721,500 | 26,452 |

The ticking fixture performs 80% fewer redraws. These numbers do not establish
panel FPS, CPU utilization, power savings, physical display quality, or
end-to-end application performance. The fixed-time case specifically tests
unchanged values, not normal wall-clock behavior over ten seconds.

Functional assertions cover unchanged values, second/date rollover, 12/24-hour
format changes, backward clock corrections, timer running/paused/reset states,
stopwatch running/stopped/reset states, arc values, and label recreation.

### Integration validation

- PASS: both baseline and optimized host runs at 480px and 720px.
- PASS: production Brookesia app/lifecycle rendering via
  `python3 tools/capture_readme.py --output-dir /tmp/crystal-p4-optimization-captures`.
  Clock render visually reviewed; generated images remain outside the repo.
- PASS: signed ESP32-P4 firmware build using the existing local IDF setup.
  Signed image size: 0x4d1000 bytes; 0x32f000 bytes (40%) free in the 8 MiB OTA slot.
- Initial agent session: no device flash or physical measurements were performed
  because no ESP serial port was visible. Subsequent user-run Clock/Weather
  acceptance and boot log review are recorded below; comparative physical
  performance measurements remain outstanding.
- NOT RUN: full S3 firmware build/device regression; host coverage is not a
  substitute for it.

Local build log: `/tmp/crystal-p4-optimization-build.log`. Temporary logs and
images are not durable release evidence. The measured host results are
recorded above and reproducible with the commands provided.

## User device acceptance and serial review — 2026-11-20

The user reports that all requested Clock and Weather functional steps passed,
with no problems observed so far. Accept this increment's interactive checks on
that basis; it does not close overall P4.4 or establish long-duration stability.
Stopwatch and visual/format checks are user-reported, not independently proven
by the serial events.

[Selected serial evidence](../../test-evidence/p4-phase4/2026-11-20-clock-weather-excerpt.txt)
retains original line numbers and the original attachment's SHA-256. The full
capture contains 508 lines spanning approximately 198.5 seconds (3m 19s),
with one boot sequence. No panic, watchdog timeout/reset, heap-corruption report,
or display-underrun report appears in this capture. Watchdog subscription and
the C6 startup reset are initialization messages, not observed runtime failures.

- P4 rev1.3, 360 MHz; application IDF v6.1.1 and version 0.17.0. The bootloader
  reports v6.1. The logged ELF prefix `6a02c7c61` matches the local built ELF's
  SHA-256 `6a02c7c618c4be5354c86e4337e01f6772447c3c799db6f502110382105be003`.
  This is a prefix match, not independent full flash verification. The logged
  application compile timestamp is November 19, 2026, 02:36:20; it is build
  metadata, not the review/capture date.
- Clock pause/resume and repeated Clock/Weather recreation are visible: eight
  onCreate events for each app. Countdown start, pause, resume, reset, and two
  expirations with successful alarm playback and completion toasts are logged.
- Wi-Fi acquires IP at 12.887s and SNTP synchronizes system time and RTC at
  16.802s. This is startup evidence, not a deliberate AP-loss recovery test.
- HTTP statistics finish at seven requests, one success, six cancellations,
  zero failures and zero retries. The successful Weather response is HTTP 200
  with a 468-byte body in 1,932ms. Cancellations accompany app departure; the
  HTTP implementation maps cancellation to ESP_ERR_INVALID_STATE. These
  callbacks do not indicate six transport failures. Brookesia's one-running-app
  warnings correspond to the configured lifecycle policy.
- Across all seven logged HTTP release snapshots, internal free memory is
  222,851 bytes and the largest internal block is 147,456 bytes. PSRAM free
  ranges from 25,457,080 to 25,462,656 bytes in these snapshots and ends at
  the higher value. This narrow window does not prove leak-free operation.
- No crystal_ui_perf samples are present; no measured device FPS improvement
  or before/after render-time comparison can be concluded.

### Findings carried into qualification

1. **Brightness migration persistence:** the captured firmware used
   brightness.scale and reported ESP_ERR_NVS_KEY_TOO_LONG. Both read and write
   references are now renamed to bright.scale (12 characters), as requested by
   the user. The actual brightness preference key is unchanged. Device
   reboot/persistence validation is pending. On the first boot with this fix,
   the existing migration can still map a saved 95 to 100 or 0 to 1 before
   recording the marker; subsequent boots should retain newly selected values.
2. **Package signing:** the image reports no initial trusted package signing
   key. Signed-package qualification still requires the intended trusted-key
   provisioning flow. Application firmware signing is a separate mechanism.
3. **Boot/display diagnostics:** GPIO27 ownership and unsupported panel swap-XY
   diagnostics persist, followed by successful display initialization. GPIO53
   ownership and audio configuration warnings also appear before successful
   alarm playback. Functional success does not by itself resolve ownership.
4. **C6 version discovery:** host=3.0.10 / coprocessor=0.0.0 and a major-version
   warning persist despite working network traffic. Preserve the working C6;
   this log is not evidence that a C6 firmware update is needed or occurred.
5. **Bus startup budget:** Bus Lite onCreate takes 2,239ms against its 200ms
   budget. Track as a separate startup responsiveness issue; this capture
   does not qualify Bus performance.

Next: an initial one-hour mixed Clock/Weather run, followed by the plan's
24-hour soak with periodic memory snapshots, repeated app switches, and
network recovery exercises. Record elapsed duration and workload, check
post-request/post-app-close memory at comparable states, and retain reset,
watchdog, display, and HTTP error events. Package/OTA, full S3 regression,
and other untested P4.4 gates remain open independently of this app acceptance.

## Next device measurement

Use the same display brightness, CPU/power mode, network state, resource-overlay
visibility, and workload on baseline and candidate builds. Measure Clock idle,
running timer/stopwatch, launcher swipes, and concurrent HTTP activity.
Record redraw count/time, internal and PSRAM free/largest-block values, and
watchdog/display-underrun events. Existing crystal_ui_perf debug logging reports
redraw work rather than panel VSYNC FPS; ensure it is enabled consistently on
both builds before relying on serial captures.

Keep the tested 360 MHz, PPA-off, hardware-AES-off configuration for baseline
measurements. AES, PPA, buffer, and refresh-period changes are separate
experiments requiring device evidence. The two 8 MiB OTA slots and 10 MiB apps
partition already exist; repartitioning is not part of this optimization.
