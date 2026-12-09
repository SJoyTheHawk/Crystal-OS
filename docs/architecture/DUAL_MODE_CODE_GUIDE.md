# Crystal OS Dual-Mode Code Guide

**Status:** Phased implementation map
**Reviewed:** 2026-12-10
**Current work:** Phases 1 and 2 complete; Phase 3 fixed-app boot confirmed with failure recovery pending; Phase 4 touch and LAN checks passed, USB/button checks pending

The authoritative statuses and exit criteria are in [DUAL_MODE_SYSTEM_ARCHITECTURE.md](DUAL_MODE_SYSTEM_ARCHITECTURE.md). The prior version contained code samples for nonexistent classes and components. Treat those samples as retired; use the paths below as the current integration map.

## Current code boundaries

| Responsibility | Current code | Dual-mode impact |
|---|---|---|
| Firmware composition and app factories | `main/CMakeLists.txt`, `main/main.cpp` | Phase 2 profile selection and Phase 3 selected-app-only composition are implemented |
| App catalog, persisted enable/order state, packages | `components/crystal_registry`, `components/crystal_package` | Phase 3 kiosk install bypasses package catalog and persisted Personal ordering |
| Phone startup and app lifecycle | `main/main.cpp`, ESP-Brookesia phone manager | Phase 3 starts the selected fixed app; P4 boot confirmed, failure recovery remains to verify |
| Gestures, app switching, Settings and system pages | `components/crystal_shell` | Phase 4 guards Home/app-switch/Quick Settings/Settings and management entry points; hardware checks remain |
| LAN pairing/API and USB developer package install | `components/crystal_control`, calls in `main/main.cpp` | Phase 4 blocks LAN enable and does not start the USB installer in kiosk; negative tests remain |
| Package trust | `components/crystal_signature`, `components/crystal_package` | Phase 5 must define production key ownership and update trust |
| Boot and OTA rollback | `main/crystal_crash.c`, `main/crystal_update.c` | Phase 6 must integrate kiosk-specific crash-loop and recovery behavior |

The current implementation now has a project deployment Kconfig choice, but there is no `CrystalShell` class, `crystal_settings` component, or `card_reader` factory. The actual shell API is the C function `crystal_shell_init(ESP_Brookesia_Phone *)`. The registry includes writable package state, so it cannot decide kiosk authority; kiosk startup bypasses package synchronization and accepts only one firmware-owned entry.

## Phase 1 — Baseline and deployment contract

**Status: Complete (2026-12-10).** This phase changed the architecture documents only.

Checks completed:

- [x] Compared the three guides with `main/main.cpp` and `main/CMakeLists.txt`.
- [x] Verified built-in app IDs and that there is no `card_reader` app.
- [x] Verified the registry restores package/app state and the shell owns settings and navigation.
- [x] Identified local management and USB package install entry points that require a kiosk policy.
- [x] Replaced sample PIN/web unlock designs with a requirement for a separately threat-modeled service process.
- [x] Defined a phase sequence and measurable exit gates in the system architecture.

No firmware mode setting or kiosk behavior was added in this phase.

## Phase 2 — Build profiles

Add build-time mode configuration while preserving the current default Personal build. Keep Personal and Kiosk configurations in separate build directories so a stale `sdkconfig` cannot silently carry a mode selection across builds.

Implementation checks:

- [ ] Decide the project Kconfig integration point and define mutually exclusive Personal/Kiosk profiles, defaulting to Personal.
- [ ] Define a kiosk app ID setting whose allowed values are validated against compiled factories; reject empty and unknown values.
- [ ] Create reproducible Personal and Kiosk configuration/build commands or scripts.
- [ ] Ensure the existing default build and artifact stay Personal until explicitly selected otherwise.
- [ ] Configure/build both profiles cleanly for each target in the supported build matrix.
- [ ] Record config identity in build metadata/logs so a deployed image's mode is visible to technicians.

**Gate:** both profile builds pass, invalid kiosk IDs fail early, and the default build is still Personal. This phase adds configuration only; it must not advertise kiosk lockdown before the later phases implement it. The profile should therefore carry an explicit development/experimental warning until the full kiosk gates pass.

Build commands (run after activating the intended ESP-IDF environment):

```sh
tools/build_profile.py --target esp32p4 --mode personal
tools/build_profile.py --target esp32p4 --mode kiosk --app clock
tools/build_profile.py --target esp32s3 --mode kiosk --app weather
```

Each command writes to a separate `build/profiles/<target>-<mode>[-<app>]` directory. Supply a different `--build-dir` when preserving an existing profile.

**Status: Complete for the current ESP32-S3 and ESP32-P4 build targets (2026-12-10).** `main/Kconfig.projbuild` adds the Personal/Kiosk choice and `CRYSTAL_KIOSK_APP`; `main/CMakeLists.txt` validates the ID against target-compiled factories and labels Kiosk experimental. `sdkconfig.defaults` retains Personal mode. `tools/build_profile.py` creates a dedicated build directory for each target/profile. An existing P4-only helper dependency was made target-conditional so the S3 profile configures. The profile helper itself was run against the P4 Personal build and completed successfully.

Verification evidence:

- [x] P4 Personal configure/build passed; artifact: `/private/tmp/crystal-dual-personal/crystal_os.bin`.
- [x] P4 Kiosk configure/build passed; artifact: `/private/tmp/crystal-dual-kiosk/crystal_os.bin`.
- [x] S3 Personal configure/build passed; artifact: `/private/tmp/crystal-dual-s3-personal/crystal_os.bin`.
- [x] S3 Kiosk configure/build passed; artifact: `/private/tmp/crystal-dual-s3-kiosk/crystal_os.bin`.
- [x] P4 Kiosk with `CRYSTAL_KIOSK_APP="does_not_exist"` failed CMake with the supported ID list.
- [ ] Add deployment mode and selected kiosk app to release build metadata; release integration is deferred to Phase 7.

**Checkpoint:** Phase 2 passes for the current target matrix. Builds were isolated under `/private/tmp`; no device was flashed.

## Phase 3 — App composition and fixed startup (failure check pending)

Kiosk startup now selects one firmware-owned built-in factory by the validated `CRYSTAL_KIOSK_APP` ID. It skips package catalog mounting/factory binding, requires exactly one available built-in entry in the registry, ignores persisted enable/order values, and logs the selected fixed app. The existing shell starts the sole installed app at index zero, so persisted current-card state cannot select a different app in this profile.

Code/build checks:

- [x] Kiosk firmware links only the selected approved app component plus shared system components.
- [x] The selected app is started after required services are ready; kiosk starts at its sole registry entry.
- [ ] Empty, missing, or failed target startup enters a restricted recovery state (currently standard boot failure handling remains).
- [x] Registry host tests confirm kiosk ignores persisted Personal enable/order state; Personal registry behavior tests still pass.
- [x] Connected P4 Kiosk Clock image booted; serial log reports `Clock lifecycle: onCreate` and `active card 1/1: clock`.
- [ ] Fault-inject missing/failed app and verify restricted recovery; Personal-mode touch/navigation regression remains a hardware check.

**Gate:** boot tests prove one fixed foreground app in Kiosk and normal app selection in Personal, including after factory reset and upgrade. Code/build checks pass; device boot evidence is pending.

**Device checkpoint:** ESP32-P4 revision 1.3. The experimental image was flashed after authorization. Serial logs confirm the fixed Clock app started and the USB package-install transport was disabled. The screen was not independently inspected; touch/button behavior and failure recovery remain open. The log also reported an ESP-Hosted host/coprocessor major-version mismatch before Wi-Fi subsequently acquired an IP; track under Phase 7 qualification.

## Phase 4 — Kiosk interaction and control-plane lockdown (touch passed; service checks pending)

Apply the mode policy in `components/crystal_shell` and at control entry points. Hiding controls is not sufficient if gestures, physical buttons, shell APIs, LAN routes, or USB paths can still invoke them.

Implemented and checked at source/build level:

- [x] Home, app-switch and system Back paths cannot reveal the launcher; Settings, Quick Settings, Developer Tools and app-management entry points are guarded.
- [x] P4 public long-hold reboot affordance is omitted in kiosk; clear-data and live registry changes are rejected.
- [x] LAN control enable returns false and shell control workers are blocked; kiosk startup skips USB package-install transport.
- [x] Registry host tests reject multiple/package entries and ignore stored Personal ordering/enabled state.
- [x] User-tested P4 touchscreen: Home, card-switch, and Quick Settings swipes do not leave Clock; Clock app controls remain usable.
- [x] Direct LAN negative check: the device was reachable, but TCP port 80 refused the connection (control HTTP server not listening).
- [ ] Hardware-test physical buttons against the selected app's workflow and confirm system Back cannot close the fixed app.
- [ ] Directly probe the USB installer protocol and verify no response; verify customer reboot/log-export paths remain unavailable.
- [ ] Run the complete Personal-mode hardware regression suite.

**Gate:** a customer can operate only the kiosk app's defined workflow; each system input/control path has a passing allow/deny test. Current code/build checks are not a deployment qualification.

## Phase 5 — Service and update security

Design service access from an explicit threat model, then implement the approved method. Define who provisions credentials and keys, how service access is audited, how it expires, and how a device is recovered if service credentials are lost. Review OTA and package signing separately: signature verification says who signed bytes, while policy decides whether those bytes may be installed or run.

Checks:

- [ ] Document physical and network attackers, service roles, key ownership, reset policy, and field-recovery ownership.
- [ ] Provision per-device or deployment-controlled credentials without shared defaults.
- [ ] Define production signing-key custody and image verification for release.
- [ ] Reject unauthorized service, package, downgrade, and firmware-update requests.
- [ ] Test authorized maintenance, revocation/expiry, factory reset, and recovery.

**Gate:** security review accepts the threat model and test results before kiosk mode is described as secured for deployment.

## Phase 6 — Failure handling and recovery

Use existing boot/OTA rollback mechanisms where appropriate, but define kiosk behavior explicitly for a missing app, launch failure, app crash loop, watchdog reset, damaged package storage, and interrupted update. Never fall back to the Personal launcher as a convenience.

Checks:

- [ ] Define bounded retry and crash-loop thresholds.
- [ ] Keep recovery UI restricted and free of customer access to other apps.
- [ ] Verify OTA rollback restores a valid kiosk image and target.
- [ ] Fault-inject power loss during update/storage work and verify recovery.
- [ ] Preserve a documented physical/service recovery route.

**Gate:** fault tests recover within the documented time and never broaden customer privileges.

## Phase 7 — Device qualification and release

Qualify each supported board/target and kiosk app as a deployment unit. Do not infer production readiness from a successful compile or the v0.17.0 development release.

Checks:

- [ ] Clean reproducible builds and signed artifact manifest for both profiles.
- [ ] Touch/button/network/update/reboot and app crash tests on target hardware.
- [ ] Long-duration soak and storage-capacity tests.
- [ ] Security and recovery test reports reviewed.
- [ ] Release notes state target hardware, signing status, and known limitations.

**Gate:** publish only the profiles that have passed their own qualification checklist.
