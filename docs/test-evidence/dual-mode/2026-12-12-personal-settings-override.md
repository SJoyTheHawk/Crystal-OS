# Personal Settings override checkpoint — 2026-12-12

## User-requested scope

Replace administrator Settings with Personal mode's existing settings first.
Stop after the override. The user will switch AI models before applying the
plan documents' changes to the options. Do not interpret this checkpoint as
completion of the kiosk Settings policy or deployment qualification.

## Implementation

- `settings_populate_options()` owns the existing Personal option list and
  callbacks. Both `settings_open()` and `admin_settings_open()` call it.
- The root is titled Settings and contains Network, Display & Power, Sound,
  Region & Time, Manage Apps, Developer Tools and System, in Personal order,
  with the same summaries and row controls. Existing subpages are reused.
- The separate narrow administrator form is removed. PIN access, the fixed
  app beneath the overlay, the Admin mode banner, explicit sign-out, three-minute
  idle expiry and the absolute 30-minute limit remain in place. Closing Settings
  keeps the session active.
- Shared dropdown lists remain part of the admin activity surface even when
  LVGL reparents them outside the page; opening them restores the banner above
  the list. This preserves the earlier session behavior on the shared pages.
- Backend guards were not relaxed. In particular, Developer Tools' existing
  kiosk entry guard still rejects its callback, and LAN/USB services, fixed-app
  composition and management-action guards retain their existing restrictions.
  All Personal root rows are present at this intermediate UI checkpoint; the
  next model must reconcile visible options with the plan's intended policy.

## Validation

- Compared the shared option-builder body with Personal Settings at commit
  `675c34f`: exact match, including summaries, order and callbacks.
- `python3 tools/test_kiosk_quick_settings.py --output-dir /private/tmp/crystal-settings-override-review`:
  PASS for 480x480 and 720x720 with ASan/UBSan. Checks include the shared root,
  Display & Power options, brightness action, System options, PIN flow and
  Settings close without sign-out.
- `python3 tools/test_kiosk_admin_session.py`: PASS for the portable session
  clock and both UI sizes, including interaction on the reparented dropdown,
  nested-page expiry, restart-confirmation expiry, sleep and app failure.
- `python3 tools/test_kiosk_control.py` and
  `python3 tools/test_shell_control_launch.py`: PASS. Existing service guards
  and Personal Settings return/restore behavior are retained.
- P4 Kiosk/Clock build: PASS in `/private/tmp/crystal-quick-settings-p4`;
  log `/private/tmp/crystal-settings-override-p4-build.log`.
- P4 Personal build: PASS in `/private/tmp/crystal-dual-personal`;
  log `/private/tmp/crystal-settings-override-personal-build.log`. ESP-IDF
  component discovery needed to run outside the sandbox for macOS process
  inspection; no source change was needed to resolve the sandbox restriction.
- `git diff --check`: PASS.

Host previews are synthetic renders, not physical screen captures. S3 was
covered by host UI checks, not a fresh firmware build or physical test in
this increment.

## P4 flash for user confirmation

- Flashed the P4 Kiosk/Clock override from
  `/private/tmp/crystal-quick-settings-p4/crystal_os.bin` through
  `/dev/cu.usbmodem5C930124901`. Build configuration confirms `esp32p4`,
  `CRYSTAL_MODE_KIOSK=y` and `CRYSTAL_KIOSK_APP="clock"`.
- Application-only write at `0x30000`: 4,395,008 bytes; esptool verified the
  written hash and issued a hardware reset. PIN/configuration partitions
  were not written. Log: `/private/tmp/crystal-settings-override-flash.log`.
- Image SHA-256:
  `4cfd97f2b74cf6de42f5352d1cfd0e3305ac5ffddb8e929627f39b2dcf5841f0`.
- Touchscreen acceptance of this override awaits the user's confirmation.

## Handoff boundary

Continue from this shared Personal Settings baseline. Read the current revised
plan and design guide, then make the agreed kiosk-specific option changes as
a separate increment after the model switch. Do not re-create another custom
Settings layout or change the accepted Quick Settings/PIN UI as part of the
override.


## Subsequent Settings refinement — 2026-12-12

The user approved continuing from the override with the existing shared controls.
Kiosk Settings now omits only Manage Apps and Developer Tools; Location, timer
sounds and Check for Updates remain. Personal mode retains its complete option
list. Quick Settings creation and gesture handling reject opening while the
Settings page stack is nonempty, including the gesture-release path. Closing
Settings preserves the admin session and permits Quick Settings again.

The updater is unchanged. Separate feeds and validation by board, mode and fixed
kiosk app are the next increment. The shared stable feed and hard-coded S3 target
in the current updater do not establish kiosk OTA readiness.

Validation for this refinement:

- `test_kiosk_quick_settings.py`: PASS with ASan/UBSan at both screen sizes;
  checks hidden destinations, retained System options, fresh/already-owned pulls
  on root/nested pages, an open dropdown, keyboard state, restart confirmation,
  direct creation rejection, and swipe reopening after Settings closes.
- `test_kiosk_admin_session.py`: PASS at both screen sizes, including expiry and
  activity on dropdowns, nested pages and restart confirmation.
- `test_kiosk_control.py` and `test_shell_control_launch.py`: PASS.
- Personal root-builder comparison against commit `675c34f`: exact match after
  removing the new kiosk-only conditional around the two prohibited rows.
- P4 Kiosk/Clock and P4 Personal firmware builds: PASS.
- Logs: `/private/tmp/crystal-settings-refinement-{ui,session,control}.log` and
  `/private/tmp/crystal-settings-refinement-{p4,personal}-build.log`.
- Touchscreen acceptance remains a user check; host keyboard coverage uses the
  fixture's keyboard state, not a physical keyboard interaction.

Refinement flashed to P4 Kiosk/Clock through `/dev/cu.usbmodem5C930124901`:
application-only write at `0x30000`, 4,395,008 bytes, hash verified and hardware
reset issued. Stored PIN/configuration partitions were not written. Flash log:
`/private/tmp/crystal-settings-refinement-flash.log`. Image SHA-256:
`8e04729ed3d09252d37cdd2add9e39522ddadf43d2d3660372609810f149bfe4`.
Physical touch acceptance is pending; no fresh boot-log capture was taken.
