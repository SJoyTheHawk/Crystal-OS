# Quick Start for Implementation

**Updated:** 2026-12-10

Start with the [revised plan](DUAL_MODE_REVISED_PLAN.md) and the
[implementation status](IMPLEMENTATION_STATUS.md). All dual-mode and card
reader planning documents live together in this folder; the [index](README.md)
explains their roles.

## Current implementation

Kiosk auto-start already exists: `main/main.cpp` selects one compiled factory,
`crystal_registry_install()` bypasses persisted app enable/order state, and
`crystal_shell_init()` starts it through Brookesia's START event. The shell
rejects a different or multiple installed apps and reports startup failure.
Kiosk startup also preserves the Personal profile's saved card selection.

Existing kiosk policy disables Home, app switching, Quick Settings, Settings,
and developer management entry points. Keep these restrictions while service
access is designed. The older proposal to expose Quick Settings in kiosk mode
has not been approved against the current deployment contract.

The `crystal_card_reader` component provides a lifecycle skeleton and a bounded
host-tested `CardFrameParser`. Its stable registry ID is `card_reader`; its
display name is `Card Reader`. Back stays inside the app. The parser accepts
the `c=<card_id><XOR checksum>\n` protocol and suppresses the latest accepted
card for 10 seconds. UART, GPIO, authorization, file transfer and the admin
portal remain later work. Do not add UART or select pins before the external
reader is connected and wiring is confirmed.

## Build the first increment

Activate the local ESP-IDF environment, then use an isolated profile build:

```bash
source /Users/szemy/.espressif/v6.1.1/esp-idf/export.sh
python tools/build_profile.py --target esp32p4 --mode kiosk --app card_reader
```

Use `--target esp32s3` for the S3 board, or `--app clock` to check the existing
Clock startup path. This keeps the normal `sdkconfig` and build separate.
`CRYSTAL_KIOSK_APP` is a validated string field, not an app dropdown.

To test on a board, flash the corresponding profile's build directory using
its generated configuration. The expected card reader result is a blank app
screen with `Card Reader onCreate (component skeleton)` in the logs. Card
Reader must remain foreground after Back and Home input. Record P4 and S3
results independently; a host test or compilation does not prove device boot.

## Read the guides correctly

- [System architecture](DUAL_MODE_SYSTEM_ARCHITECTURE.md): current deployment
  contract and earlier implementation/device evidence. Its original reference
  section is historical, and its phase numbers differ from the revised plan.
- [Code guide](DUAL_MODE_CODE_GUIDE.md): current source map. Do not copy snippets
  from its restored original reference section.
- [Audit findings](CODEBASE_AUDIT_FINDINGS.md): earlier snapshot explaining API
  mismatches; its claim that runtime startup is missing is outdated.
- [Card reader plan](CARD_READER_DEVELOPMENT_PLAN.md),
  [code guide](CARD_READER_CODE_GUIDE.md), and
  [design guide](CARD_READER_DESIGN_GUIDE.md): migration requirements and
  patterns. Check examples against the current `CrystalApp` lifecycle and
  `CrystalAppEntry` registry APIs before implementation.

## Next tasks and decisions

**Current sequence:** The P4 Clock dual-mode checkpoint is tagged v0.18.0 and
the host-only Phase 5.2 parser is implemented. Continue remaining kiosk
qualification. The external reader will use serial, but is not connected; do
not add or enable a UART driver or assign GPIO pins yet. See
[kiosk operation](KIOSK_MODE_OPERATION.md).

Settle SFTP versus HTTPS and authenticated maintenance access before
implementing network transfer or the portal. Those decisions do not block an
offline protocol parser.

Track implementation and verification separately in
[IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md). Restricted recovery is implemented with P4 fault-test evidence; remaining
physical input, service and deployment qualification checks stay open.
