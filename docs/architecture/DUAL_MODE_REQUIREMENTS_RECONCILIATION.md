# Dual-Mode Requirements Reconciliation

**Purpose:** Track the original guide material through the phased implementation plan.
**Baseline:** Original guides at release `v0.17.0`; current firmware and phase tracker reviewed 2026-12-10.

The original guides are restored in full in the companion documents, but their code snippets are historical proposals. Restoration does not mean every snippet should be copied into firmware. This ledger makes that distinction explicit: valid requirements are assigned to an implementation phase, unsupported examples are replaced with repository-specific designs, and rejected or deferred proposals have a stated reason and status.

## Status vocabulary

- **Implemented:** Present in firmware or tooling; phase evidence is recorded.
- **Partial:** Some relevant behavior exists; remaining checks or design work are listed.
- **Planned:** Assigned to a phase, not yet implemented.
- **Replaced:** The goal remains, but the historical mechanism is unsuitable or mismatches the actual codebase.
- **Deferred:** Not needed for the Personal/Kiosk release plan unless product requirements change.

## Code guide reconciliation

| Original material | What remains useful | Disposition and phase | Status |
|---|---|---|---|
| §2 Build configuration: Kconfig, conditional CMake, macros | Build-time selection, default Personal profile, validated built-in kiosk app, isolated build directories | Reimplemented using project Kconfig, actual target app factories, and `tools/build_profile.py`; Phase 2 | Implemented; generated image metadata is unsigned |
| §3 Shell modifications: initialization, fixed-app startup, Home/Back behavior | Keep mode policy at startup and shell boundaries; no launcher escape from kiosk | Rewritten for `crystal_shell_init`, Brookesia app manager, and current C shell APIs; Phases 3–4 | Partial; fixed-app startup and initial guards exist, crash/failure behavior remains Phase 6 |
| §3.5 Crash recovery | Do not fall back to Personal launcher; recover in a restricted state | Historical class/API is invalid; design bounded failure handling against current boot/crash/OTA code; Phase 6 | Planned |
| §4 Settings panels and admin unlock | Distinguish public customer settings from service operations | Kiosk system UI is guarded; public PIN/admin overlay proposal is replaced by threat-modeled maintenance; Phases 4–5 | Partial; settings escape guards exist, maintenance design is open |
| §4.2–4.3 PIN and web-token authentication | Service access must be authorized, revocable, and operationally recoverable | Do not implement sample `000000` PIN, shared token derivation, or unauthenticated web unlock. Define credential ownership and protocol first; Phase 5 | Replaced; no kiosk service authentication implemented |
| §5 App registration | Kiosk target must map to a firmware-owned app factory | Implemented using the actual built-in app table and validated IDs; Phase 3 | Implemented for supported built-in apps; `card_reader` lifecycle skeleton added 2026-12-10, P4/S3 builds and host lifecycle checks pass |
| §6 Unit/integration testing | Verify both profiles, policy rejection paths, and regressions | Current build-profile and registry tests cover configuration and persisted state; remaining device/control tests stay in their phase gates; Phases 2–4, 7 | Partial |
| §7 Memory and stack tuning | Measure actual target/app budgets before setting limits | Old admin-specific allocation advice has no corresponding feature. Measure current kiosk app and boot headroom during qualification; Phase 7 | Planned where measurements show a need |
| §8 Build recipes and script | Repeatable isolated profile build commands | Replaced by README commands and `tools/build_profile.py`; Phase 2 | Implemented |
| §9 Runtime/auth debugging | Make deployed mode and target visible to technicians without exposing secrets | Startup logs report mode/app; `deployment.json` records source and image hash. Never log credentials; Phase 2/7 | Partial; unsigned metadata exists, signed release manifest is Phase 7 |
| §10 Common pitfalls | Guard all control entry points; use validated IDs; do not rely on hiding UI | Applied to shell, registry, LAN control and USB package install; Phase 4 | Partial; direct USB/button and Personal regression checks remain |
| §11 old implementation checklist and §12 effort estimate | Sequencing and exit checks | Old phase numbers conflict and effort estimates rely on imaginary classes/components; superseded by the current phase tracker | Replaced |

## Design guide reconciliation

| Original material | What remains useful | Disposition and phase | Status |
|---|---|---|---|
| §2 Design principles and anti-patterns | Shared core, mode at boundaries, build-time profile, fail closed | Retained in the deployment contract and architecture direction | Implemented as design constraints |
| §3 Personal/Kiosk UX and navigation flows | Personal keeps normal navigation; kiosk stays in one approved app | Rewritten against actual touch and Brookesia behavior; Phases 3–4 | Partial; P4 touch test passed, buttons and regression checks remain |
| §4 Kiosk indicators and settings layouts | Clearly distinguish customer tasks from service tasks | Old unlocked/admin screen layout depends on rejected auth flow; specify only after kiosk product requirements; Phase 5 | Replaced / open design decision |
| §4.3 PIN and web-token unlock UX | Service process needs a usable operator workflow | Historical screens are not authorization design; replace after threat model and credential lifecycle are agreed; Phase 5 | Replaced; no public unlock UI planned |
| §5 Settings information architecture and configuration hierarchy | Build choice is fixed; only required customer functions belong in kiosk | Build hierarchy exists. Customer Wi-Fi/provisioning and service settings need deployment-specific requirements; Phases 4–5 | Partial |
| §6 Shell and auth state machines | Model active app, overlays, failure, and maintenance states explicitly | Current fixed-app state exists implicitly; add failure/recovery states in Phase 6. Retire admin-auth states until a service design exists | Partial / planned |
| §7 Boot/runtime/network failure handling | Bounded retries, no launcher fallback, preserve one-app restriction | Implement against current boot, crash, and OTA paths; Phase 6 | Planned |
| §8 Lockdown, authentication, and data protection | Reduce public control paths and protect service/update authority | Initial shell/control guards are Phase 4; credentials, signing, data policy, and update authorization are Phase 5; recovery is Phase 6 | Partial / planned |
| §9 Accessibility and localization | Preserve operability for intended users in both profiles | Apply to actual supported screens and kiosk app; confirm requirements during qualification; Phase 7 | Planned qualification item |
| §10 Boot time, memory, responsiveness | Measure on supported hardware and selected apps | No historical numeric target is accepted without baseline evidence; define and record qualification targets; Phase 7 | Planned |
| §11 Validation and usability | Check mode selection, navigation, settings, failure recovery, and security | Converted to explicit phase gates; no admin PIN usability test until a service model exists | Partial |
| §12 Multi-app kiosk, role-based settings, remote management | Possible future product capabilities | Out of current scope; require separate user/product approval and threat model | Deferred |
| §13 Decisions log and §14 summary | Keep rationale and current outcome discoverable | This ledger plus the system phase tracker replace the old decision history as the active record | Replaced |

## System architecture reconciliation

| Original material | What remains useful | Disposition and phase | Status |
|---|---|---|---|
| §§2–3 shared core, mode differences, Kconfig, conditional app compilation | One codebase; build-selected profile; only firmware-approved kiosk target | Reimplemented in current Kconfig, CMake, main app table, registry; Phases 2–3 | Implemented for current S3/P4 targets |
| §4 shell startup, gestures, app lifecycle | Fixed target startup and no ordinary path back to launcher | Mapped to actual C shell API and Brookesia manager; Phases 3–4 | Partial; failed-app recovery is Phase 6 |
| §4 Settings and app registration | Enforce policy in shell and registry rather than UI alone | Initial guards and fixed built-in factory mapping exist; Phases 3–4 | Partial; hardware/negative checks remain |
| §5 hybrid admin authentication | Operators need a secure service procedure | Old hybrid PIN/web design is not carried forward. Threat model, credential custody, authorization, audit, expiry, and recovery must be specified before implementation; Phase 5 | Replaced; security design not complete |
| §6 network services and kiosk portal | Public mode must not expose management routes | LAN control enable is blocked in kiosk; port check on connected device refused TCP/80. Any future service endpoint requires Phase 5 design | Partial; direct route/USB negative tests remain Phase 4 |
| §7 flash layout and DRAM budgets | Keep app and OTA storage assumptions explicit; measure resource needs | Existing partition layout is not changed by dual mode. Re-evaluate storage/memory only with actual kiosk app and signed update design; Phases 5 and 7 | Deferred pending measurements/design |
| §8 build targets, recipes, factory configuration | Reproducible profile builds and known app/target matrix | README/helper support current P4/S3 profile builds; Phase 2 | Implemented; release signing remains Phase 7 |
| §9 mode/shared/transition testing | Test both modes and policy boundaries | Current tests and gates are assigned to Phases 2–4 and 7; there is no in-place mode transition by contract | Partial |
| §10 migration and development workflow | Preserve Personal behavior and avoid stale build configuration | Separate build dirs, Personal default, and README build instructions; release/upgrade policy is Phase 7 | Partial |
| §11 lockdown and network security | UI hiding alone is insufficient; block every actual entry point | Initial app, shell, LAN, and USB guards mapped to Phase 4; service/update security to Phase 5 | Partial |
| §12 multi-app kiosk, remote management, dynamic unlock | Future expansion options | Not in current ATM-style fixed-app scope; revisit only with explicit requirements | Deferred |

## Overall status and next implementation sequence

The guides are **not yet fully implemented**, and it would be inaccurate to describe the dual-mode plan as complete or deployment-ready. The restoration recovered the full historical text; this ledger now accounts for its substantive sections and identifies their phase or disposition.

1. **Phase 1 — Baseline and requirements trace:** This reconciliation is the trace from the original guides to the current plan. Keep the phase complete only while this ledger and the system phase tracker stay synchronized.
2. **Phase 2 — Build profiles:** Implemented for current targets. The helper now emits unsigned image metadata; Phase 7 must define signing and release publication.
3. **Phase 3 — Fixed app composition/startup:** Implemented and P4 boot observed. Add controlled failure behavior and fault tests in Phase 6.
4. **Phase 4 — Interaction/control lockdown:** Initial guards and the reported P4 touch check are present. Complete direct USB/button checks, LAN/API rejection coverage, and Personal-mode hardware regression.
5. **Phase 5 — Service/update security:** Not implemented. First agree the threat model and operations/credential ownership; then implement and test. Do not revive the old PIN/web examples as-is.
6. **Phase 6 — Failure/recovery:** Not implemented. Specify bounded crash/retry behavior and restricted recovery; test failed startup, app crash loop, power loss, and OTA rollback without exposing Personal mode.
7. **Phase 7 — Qualification/release:** Not implemented. Measure usability/performance/resource targets, test supported hardware and updates, and publish signed artifacts plus known limits.

**Current assessment:** The work is back on a traceable plan, but the overall plan remains in progress. Only Phases 1–2 are complete; Phase 3 has a successful boot check with failure behavior pending; Phase 4 is in progress; Phases 5–7 remain open. The old implementation examples do not all return as code: valid requirements return through repository-specific designs, while unsafe or fictional examples are explicitly replaced or deferred above.
