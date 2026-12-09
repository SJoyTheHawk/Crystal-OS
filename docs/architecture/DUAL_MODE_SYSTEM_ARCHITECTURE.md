# Crystal OS Dual-Mode System Architecture

**Status:** Phases 1–2 complete; Phase 3 boot check passed, failure check pending; Phase 4 in progress
**Reviewed:** 2026-12-10
**Scope:** Personal multi-app firmware and fixed-app kiosk firmware

This document is the project-level tracker and source of truth for dual-mode work. The companion [design guide](DUAL_MODE_DESIGN_GUIDE.md) defines user-visible behavior and security boundaries. The [code guide](DUAL_MODE_CODE_GUIDE.md) maps the phases to the current source tree and their verification gates.

Examples and implementation instructions in the earlier versions of these documents were proposals, not existing project APIs. They have been checked against the repository and replaced where they described nonexistent components or unsafe kiosk behavior.

## Deployment contract

- A deployment mode is selected when building and signing firmware. A running device cannot switch itself between Personal and Kiosk modes.
- Personal mode keeps the current multi-app experience and remains the default profile.
- Kiosk mode starts one explicitly selected, firmware-approved application and does not expose a launcher or ordinary-user system controls that can leave that application.
- The kiosk application must be built into the firmware allowlist for the selected target. A package found in writable app storage is not sufficient authority to become the kiosk application.
- Maintenance is a separate, controlled service operation. A kiosk screen PIN, a hidden gesture, or an unauthenticated local web portal is not a security boundary.
- Recovery must restore service without exposing the normal launcher or giving a public user app-management access.

“ATM-style” describes the fixed-purpose interaction model. It does not claim that Crystal OS is suitable for payment terminals or certified financial equipment. That requires a separate threat model, hardware security review, and operational certification.

## Repository baseline (Phase 1 evidence)

The implementation plan is based on the current source, not the earlier example code:

- [`main/main.cpp`](../../main/main.cpp) creates an `ESP_Brookesia_Phone`, registers built-in `dev_tester`, `clock`, `weather`, and `calculator` apps (plus `video` on P4), restores the package catalog, then starts `crystal_shell`.
- [`main/CMakeLists.txt`](../../main/CMakeLists.txt) currently links the multi-app components into the firmware. P4 additionally links `video_app`. There is no `card_reader` app in this repository.
- [`components/crystal_registry`](../../components/crystal_registry) combines the firmware catalog with installed packages and persists app enable/order state.
- [`components/crystal_shell`](../../components/crystal_shell) owns app navigation, gestures, Quick Settings, Settings pages, and app controls. There is no `CrystalShell` class or separate `crystal_settings` component as described by the old examples.
- [`components/crystal_control`](../../components/crystal_control) can expose authenticated LAN management routes and a USB package-install transport. Main currently starts the USB transport. These paths must be considered explicitly in kiosk policy.
- Project Kconfig currently has no deployment-mode choice. The root project has `sdkconfig.defaults`; existing Kconfig files belong to components.
- The public v0.17.0 release is an ESP32-P4 development release. Physical interaction and production signing qualification remain release limitations; kiosk mode is not part of that release.

Phase 1 itself made no firmware changes. Phase 2 adds explicit profiles, Phase 3 selects one firmware-owned app for kiosk startup, and Phase 4 now has initial UI and service guards. The current firmware state and remaining limitations are recorded under the phase tracker below.

## Phased implementation and visible gates

Each phase has an owner-visible status and an exit check. A phase is marked **Complete** only when its listed checks have evidence recorded in the code review or release record. The next phase starts after the current gate is reviewed.

| Phase | Scope | Status | Exit check |
|---|---|---|---|
| 1. Baseline and deployment contract | Verify current architecture; settle Personal/Kiosk guarantees and security boundary | **Complete** | Source paths above checked; no fictional APIs retained; behavior and non-goals documented |
| 2. Build profiles | Add a default Personal profile and explicit experimental Kiosk profile; validate kiosk app ID against compiled factories; create isolated build directories/configs | **Complete** | P4 and S3 Personal/Kiosk clean builds pass; default Personal selection confirmed; invalid kiosk app fails configuration |
| 3. App composition and fixed startup | Build only the approved kiosk app; bypass persisted launcher ordering; start it after services; fail safely if unavailable | **In progress — boot passed, failure check pending** | S3/P4 build map and registry checks pass; device boot confirms the fixed target; fault tests confirm restricted failure behavior |
| 4. Kiosk interaction and control-plane lockdown | Remove launcher/navigation escape paths and ordinary access to Settings, app management, pairing/local management, USB package install, and developer actions | **In progress — touch/LAN pass; USB and button checks pending** | Hardware input tests and LAN/USB negative tests show no public route out of the kiosk app; Personal regressions pass |
| 5. Service and update security | Define authenticated service entry, controlled maintenance, signed update policy, and production key handling | Planned | Threat-model review; unauthorized maintenance/update attempts rejected; authorized service procedure documented and tested |
| 6. Failure handling and recovery | Handle missing app, crash loops, watchdog resets, power loss, and failed OTA without exposing Personal mode | Planned | Fault-injection and recovery tests pass; every failure has a bounded, documented recovery path |
| 7. Device qualification and release | Test Personal and Kiosk images on supported hardware; soak, security, and release checks | Planned | Hardware matrix, soak results, signed artifacts, checksums, rollback test, and known limits published |

### Phase 1 completion record

**Completed 2026-12-10.** The three supplied guides were checked against `main/main.cpp`, `main/CMakeLists.txt`, the registry, shell, and control components. The resulting deployment contract deliberately keeps admin/service access out of the public kiosk UI. It also identifies dynamic package installation and USB developer upload as explicit lockdown work, rather than assuming that hiding the launcher is sufficient.

**Current phase:** Phase 4 — In progress.
**Next checks:** Fault-test missing/failed kiosk app recovery and run physical touch/button checks against the fixed app.
**Device checkpoint:** On the connected ESP32-P4 revision 1.3, the Kiosk Clock image booted; logs show `Clock lifecycle: onCreate`, `active card 1/1: clock`, and USB package-install transport disabled. Wi-Fi later acquired an IP despite an ESP-Hosted host/coprocessor major-version mismatch warning; track this under device qualification.
**Phase 4 touch checkpoint:** User tested the P4 touchscreen: Home, card-switch, and Quick Settings swipes do not expose system UI; Clock controls remain usable. Physical buttons, USB installer, and Personal-mode regression checks remain open.
**Phase 4 LAN checkpoint:** The device answered a network reachability probe, while TCP port 80 refused the connection. The local HTTP control panel was not listening during this check.
**Firmware state:** Experimental selector, one-app composition, and initial shell/control guards exist. Physical interaction, restricted recovery, maintenance security, and release qualification remain incomplete; do not deploy a Kiosk image.

## Architecture direction

Keep shared hardware, display, storage, network, and app lifecycle services mode-neutral where possible. Put mode policy at build composition, startup selection, shell input/navigation, and control-plane boundaries. Apps should not need mode checks for routine lifecycle behavior; the system decides which apps can exist and which app may be foreground.

The kiosk allowlist must be a firmware-owned mapping from a stable app ID to a compiled factory. Do not use a free-form package ID from Kconfig or NVS to load arbitrary packages as the privileged kiosk target. Keep any build configuration typed and validated before it affects startup.

Settings used by a customer (for example, Wi-Fi provisioning) must be specified per deployment and threat model. Kiosk devices should not expose a general Settings overlay merely because it is convenient for recovery. Service-only operations belong behind an explicit maintenance procedure with physical and cryptographic controls appropriate to deployment.

## Out of scope until requirements are approved

- A payment terminal, ATM, or other regulated financial security claim.
- Runtime conversion between Personal and Kiosk modes.
- A generic web unlock flow, default PIN, hidden service gesture, or role hierarchy.
- Multi-app kiosk rotations, remote fleet administration, and customer-visible app installation.
- A production secure-boot / flash-encryption claim before keys, manufacturing flow, and recovery ownership are defined.
