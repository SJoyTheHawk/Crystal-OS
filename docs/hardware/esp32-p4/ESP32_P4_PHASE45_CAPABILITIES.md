# P4.5 — New capabilities

Implementation record: 2026-11-20. Primary roadmap:
[CRYSTAL_OS_V2_P4_MIGRATION_PLAN.md](CRYSTAL_OS_V2_P4_MIGRATION_PLAN.md).

The user authorized starting P4.5 while P4.4 stability/qualification remains open.
This does not close P4.4 or certify the P4 port. The user confirmed no camera is
connected and selected the factory example's MJPEG AVI format for Video.

## Scope and status

| Capability | Status | Acceptance still needed |
| --- | --- | --- |
| P4.5.1 Camera | Architecture specified; implementation deferred until sensor is available | Sensor model, capture, controls, face detection, sustained preview |
| P4.5.2 Video | Native P4 app, MJPEG AVI, preview/play/pause/seek/replay, bundled test clip | Device decoding/colors, navigation, throughput and sustained playback |
| P4.5.3 Diagnostics | Resources: Memory, CPU, Network, Redraw | Device counters and overhead under sustained traffic |
| P4.5.4 Declarative | P4 256 KiB documents, 384 nodes, bounded metadata; S3 unchanged | Device large-dashboard responsiveness/memory |

Camera remains outstanding; Phase P4.5 as a whole is not complete. No camera
stub or nonfunctional camera launcher entry is installed.

## System integration

New apps use CrystalApp, the existing registry/launcher and the app visual area.
Status/navigation bars, Back/Home, cards and overlays remain owned by Crystal.
Media must not pause the LVGL adapter, install a second touch driver, enter
factory dummy-draw mode, or take over the audio codec.

Video follows existing dark app surfaces: title, file selector, contained preview,
seek slider, Play/Pause and concise status. A native blue/white play icon supports
launcher transforms. Diagnostics retains Resources's light Keyboard styling and
adds a sibling Diagnostics tab. Graphs have 60 samples and explicit units;
switching tabs or pausing inserts a history gap.

## Camera design — awaiting hardware

The roadmap assumed an OV5647 and an existing face-detection component. Neither
an attached sensor nor a Crystal face-detection integration is established.
The factory Camera takes over display/touch and needs lifecycle adaptation.

When hardware is available:

1. Add a P4 Camera CrystalApp and CSI worker using the board manager's shared I2C
   handle/MIPI power ownership. Pin esp_video and sensor configuration against
   the actual sensor and IDF 6.1.1.
2. Keep preview inside the app area, with bounded PSRAM buffers and explicit
   producer/consumer ownership. Publish images on the LVGL thread. Preserve the
   shell; 720 x 720 at 50 fps is an unverified target, not a guarantee.
3. Release streaming/ISP/sensor resources on pause/close. Cancellation must never
   wait on a display lock held by the closing lifecycle callback.
4. Use a bottom capture control, status/error line and settings sheet matching
   system controls. Query supported brightness/contrast/saturation controls;
   disable unsupported controls with an explanation. Sensor brightness is
   distinct from screen brightness and bright.scale.
5. Save photos atomically with bounded names and space checks. The shared 4 MiB
   SPIFFS partition contains control-panel assets; never format it or delete
   system assets to make room. Surface storage-full/read/write failures.
6. Add face detection after selecting a supported runtime/model, budgeting
   memory/worker time and validating preview-to-overlay coordinate mapping.

Hardware acceptance includes absent/wrong sensor, repeated launch/close, Home
while capturing, full storage, errors, overlay bounds, coexistence with network
and audio services, and sustained preview memory stability.

## Video architecture

The roadmap's hardware H.264 decoder claim is incorrect. The locally resolved
Espressif esp_h264 README describes a P4 hardware encoder and software TinyH264
decoder. The factory player uses MJPEG AVI and esp_new_jpeg. The user selected
MJPEG AVI; MP4/H.264 is not implemented.

Crystal uses the reference's esp_new_jpeg 1.0.2 decoder and a bounded RIFF reader
instead of the factory avi_player task/display takeover. This makes seeking,
cancellation and shell ownership explicit and host-testable.

- Classic single-RIFF AVI; one MJPG/mjpg video stream. Audio chunks are skipped.
- Dimensions at most 720 x 720; frame rate 1–30 fps. These are input limits,
  not measured playback guarantees. Slow decoding slows playback.
- Maximum file 256 MiB, JPEG chunk 512 KiB, 18,000 frames, 100,000 parsed chunks,
  container depth 8. OpenDML/multipart AVI, MP4 and other codecs are rejected.
- RIFF/chunk boundaries, stream format, dimensions, rate, JPEG markers and
  per-frame allocation are checked. Seeking addresses an indexed frame directly.
- One worker, 16 KiB PSRAM stack, 512 KiB encoded buffer, two aligned 720 x 720
  RGB565 PSRAM buffers (~2 MiB), bounded frame index.
- Worker owns files/decoder and never accesses LVGL. Two buffers transfer under
  a mutex; decoding never writes the displayed buffer. UI publishes at a 33 ms
  poll interval without waiting for I/O or decoding.
- Pause stops playback; resume remains paused until Play. Seeking while paused
  previews the chosen frame. End pauses; Play restarts from frame 1.
- Close requests cancellation and drops the UI reference. Shared state survives
  until worker cleanup. No callbacks retain the destroyed app. New launches
  wait for the previous worker to release its resources.
- No audio playback, PPA changes, display timing changes, background playback or
  automatic SD mounting.

A firmware-embedded, generated 320 x 240 / 10 fps / 2 second MJPEG test clip
allows app-flash testing without rewriting SPIFFS. The dropdown also enumerates
up to 16 direct .avi/.AVI files from /spiffs and an already mounted /sdcard.
The current Crystal board layer does not mount SD storage; mounting and pin
qualification remain a separate prerequisite. There is no new upload endpoint.
SPIFFS media can be build-provisioned via assets, but flashing storage replaces
that partition and is unnecessary for the demo.

Test clip reproduction:

    ffmpeg -f lavfi -i 'testsrc2=size=320x240:rate=10:duration=2' -an \
      -c:v mjpeg -q:v 8 -fflags +bitexact -flags:v +bitexact -map_metadata -1 \
      components/video_app/assets/demo.avi

## Diagnostics measurement contract

Sampling is once per second only while Diagnostics is foregrounded. Only the
selected inner tab samples. All widget operations run on LVGL.

- Memory: free internal 8-bit heap and PSRAM percentages; text reports KiB
  free/total and largest internal block. A single sample cannot establish a leak.
- CPU: FreeRTOS runtime deltas using ESP timer/64-bit counters, divided by elapsed
  time and processor count. 100% means total device capacity. Top six task IDs
  and utilization are listed; the graph tracks the highest task share (identity
  may change). Idle tasks are included. Task number plus handle identifies a
  prior task. IDs avoid accessing name pointers after a task can be deleted.
  Snapshot capacity is 96 tasks; exhaustion resets baseline and shows unavailable.
- Network: observed RX+TX bytes by Wi-Fi/Ethernet, KiB/s, via ESP-NETIF events.
  Packet reporting is enabled only on Network and disabled on exit/pause/close.
  Event saturation can drop samples; this is an estimate, not wire-rate/goodput.
- Redraw: LVGL monitor deltas provide average redraw ms and count. Idle intervals
  are gaps, not fictional zero-ms rendering. Monitor chaining/logging remains.
  This is not panel VSYNC/FPS and includes diagnostics' own rendering cost.

P4 defaults enable runtime statistics/64-bit counters and traffic-report support.
Runtime stats have scheduler overhead even with the page closed; packet event
emission stays off until Network is selected. Re-measure P4.4 baselines with this
build. S3 defaults are unchanged.

## Declarative budgets

| Limit | S3 | P4 |
| --- | ---: | ---: |
| UI or bindings JSON bytes per document | 32,768 | 262,144 |
| Declarative nodes | 96 | 384 |
| Bindings / actions | 64 / 64 | 256 / 256 |
| Live CrystalUI handles | 192 | 768 |
| Widget / JSON nesting | 8 / 32 | 8 / 32 |

Image/text/control limits, package permissions and install admission remain.
The facade limit includes roots and composite widgets. Existing cJSON and LVGL
allocation hooks use PSRAM. These budgets do not promise simultaneous maximum
consumption across apps or a frame rate.

## Verification

The following host tests passed with ASan/UBSan on 2026-11-20:

- test_crystal_avi.py: production reader, frames/seek, cancellation, truncation,
  malformed chunks, unsupported codecs and header mutations.
- test_video_app.py: production app/LVGL/AVI reader, mock JPEG/RTOS threads.
  Preview, play/pause, seek, replay, close during work, rapid reopen, worker/decode
  failures. This does not validate the ESP JPEG decoder binary on hardware.
- test_dev_diagnostics.py: production charts; deterministic counters; deltas,
  unavailable snapshots, tab ownership, pause and teardown.
- test_app_platform_v2.py --target esp32p4 and --target esp32s3: production package,
  registry, declarative/facade and LVGL lifecycle. Exact JSON byte/node boundaries,
  oversize rejection/cleanup, plus existing package and keyboard regressions.
- test_developer_tools_page.py: existing Settings/monitor regression.

The signed P4 firmware build passed with IDF 6.1.1: image size 0x511000 bytes,
37% free in the 8 MiB OTA slot. No flashing was performed.

Host renders of diagnostics and Video were reviewed; they show fixture values
and video pixels, not hardware captures. Build with the installed IDF 6.1.1 tree.
An initial build using the separate v6.1 tree failed in its picolibc errno.c;
no application workaround was introduced.

## Device acceptance

Update only the app partition; do not erase NVS or rewrite storage:

    source /Users/szemy/.espressif/v6.1.1/esp-idf/export.sh
    idf.py build
    idf.py app-flash monitor

1. Open Video: preview, Play/Pause, seek to both ends, replay after completion,
   Home/return, Back. Repeat 20 open/close cycles.
2. Check colors, aspect ratio, tearing, responsive shell/Quick Settings, and
   eventual PSRAM recovery after close.
3. Open Resources → Diagnostics, all four tabs, then return to Keyboard.
   Check memory, CPU IDs, network switching and redraw graphs. Network requires
   actual traffic while its tab is visible.
4. Pause/close during traffic; reopen and check normal Weather/network behavior.
5. Exercise a 256 KiB/384-node dashboard, rejection of excess limits, reopen,
   responsiveness and peak/free PSRAM on device.
6. Continue P4.4 mixed-app soak. No new device results are claimed here.

## Device feedback — 2026-11-20

The user reports Video playback working. This is an interactive playback result,
not a throughput or soak qualification. Follow-up fixes:

- Rename the launcher app to Resources. Keep the internal registry ID dev_tester
  so saved launcher configuration and control API identifiers remain compatible.
- Disable drag paging on both outer and inner tabview content containers. Tabs
  still switch through their header buttons; vertical page scrolling remains.
  This prevents app paging from starting while Crystal claims a card-edge drag.
- Video's square colored background had a two-pixel transparent inset. The shared
  launcher/switcher radius was applied to the full descriptor, so its visible
  square corners sat inside that mask. Fill the artwork canvas and leave corner
  shaping to the existing shared OS mask. No app-name whitelist or Video-specific
  shell clipping is added.

Host regression checks include real drag input on both tab levels, tab-button
selection, Resources display name, and actual Video artwork in normal/pressed/
lost-press launcher states and the card switcher. Physical gesture acceptance
remains to be repeated after app-flash.

## Automatic disable after close — 2026-11-20

The user found Resources and Video disabled without changing their switches.
Code inspection identified a deterministic cleanup defect: both apps registered
an LVGL root with CrystalApp::trackObject but only nulled its pointer in
onDestroy. The registry cleanup hook runs before Brookesia later cleans the
screen, sees objects=1, and deliberately persists enabled=false in NVS. This
explains the symptom without assuming stack overflow or NVS corruption. No
serial trace from this occurrence was supplied, so that exact device event is
not independently confirmed by a log. The expected confirming line is
"dev_tester disabled: ... objects=1" or "video disabled: ... objects=1".

Both apps now delete their tracked roots synchronously before returning from
onDestroy. Diagnostics/timers and frame-source references are stopped/detached
first. The same root cleanup defect in Ethernet was corrected. The Resources
root pointer is now assigned only after successful tracking, avoiding a stale
pointer on failed creation.

Earlier standalone app tests mocked trackObject as a no-op and cleaned the
screen after onDestroy, so they missed the registry audit window. Resources and
Video tests now compile the production CrystalResources ledger and production
trackObject callback, and assert an empty ledger immediately after onDestroy,
before screen cleanup. Both suites pass, including repeated closes and Video
worker/decode failures. Device reboot/reopen acceptance remains pending.

The fix does not overwrite persisted enable choices. After app-flash, re-enable
Resources and Video once in Settings → Apps (and Ethernet if it was disabled).
Then close/reopen each app and reboot to verify the enabled state remains saved.
No NVS erase is required.

## Standalone Ethernet app removed — 2026-11-20

At user request, remove the Ethernet app factory/catalog entry and component.
Its network status-bar artwork now belongs to crystal_shell. Keep wired network
initialization, automatic routing, Settings → Network → Ethernet details and
Resources network measurements. Existing saved Ethernet-app flags are harmless
unused preferences; no NVS reset is performed. Capture tooling and icon tests use
the shared status artwork; network Settings tests remain.
