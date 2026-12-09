# Crystal OS Dual-Mode Design Guide

**Status:** Design contract for the phased proposal
**Reviewed:** 2026-12-10
**Implementation status:** Phases 1–2 complete; Phase 3 fixed-app boot is confirmed with failure recovery pending; Phase 4 touchscreen and LAN checks passed on P4, with physical-button and USB checks pending.

The phase status and repository baseline live in [DUAL_MODE_SYSTEM_ARCHITECTURE.md](DUAL_MODE_SYSTEM_ARCHITECTURE.md). This guide describes what a user or service technician may do in each deployment mode. It is a set of requirements for later implementation, not evidence that those controls already exist.

## Personal mode

Personal mode preserves the current device behavior: users can choose among enabled apps, move between apps with supported gestures, and use the system pages and app-management functions intended for a personal device. It remains the default build profile. Phase 2 must verify that the default profile does not silently change this behavior.

## Kiosk mode

Kiosk mode is an appliance interaction model. On startup, the device enters its configured, firmware-approved app. During normal use, the customer stays in that app. There is no launcher, app carousel, app installation, general developer UI, or ordinary-user path to system administration.

```mermaid
flowchart TD
    B[Power on] --> V[Verify firmware and kiosk target]
    V -->|valid| A[Start fixed kiosk app]
    V -->|invalid| R[Restricted recovery state]
    A --> U[Customer uses kiosk app]
    U -->|app internal navigation| A
    U -->|system / home / app switch input| A
    A -->|authorized service procedure| M[Maintenance state]
    M -->|resume or reboot| V
    A -->|repeated app failure| R
```

The restricted recovery state must not expose the Personal launcher. Its screen and available actions must be designed in Phase 6 so that a failed target can be repaired without leaving a public customer with general system control.

## Control and service boundary

Treat all customer-accessible touch, buttons, network traffic, package storage, and reboot behavior as untrusted input. A kiosk policy must cover more than the Home gesture:

- Do not create launcher or app-switch controls in kiosk mode. Block their input paths too; hiding a visual affordance alone is insufficient.
- Do not expose Settings, app enable/order management, package installation/removal, developer tools, logs, pairing, or reboot controls in the customer surface.
- The current local management API and USB package-install transport are part of the system attack surface. Kiosk builds must disable or gate them by an explicit service policy.
- Do not rely on a default PIN, a customer-visible PIN prompt, a hidden touch sequence, a bearer code shown on an unsecured web page, or an open local web portal as admin authentication.
- Do not let NVS app enable/order state override the fixed kiosk target.
- Do not automatically fall back to the Personal launcher if the target app is missing or crashes.
- Do not treat signed packages alone as authorization for the kiosk target. The target must be selected from the firmware's approved factory map.

The service-entry method remains a Phase 5 design decision. Candidate controls must be assessed against physical access, network exposure, credential provisioning, key storage, audit needs, factory reset, and field recovery. Keep service details out of the customer UI unless a deployment requirement explicitly calls for a customer-operated function.

## Customer operation requirements

Before Phase 3 design is accepted, the selected kiosk application must define:

1. Which navigation belongs inside the app, including a deliberate Back action if needed.
2. Whether customers can change network or display configuration. If needed, each allowed action must be narrow and must not open a general Settings route.
3. What the display says during startup, temporary network loss, app restart, and restricted recovery.
4. Whether physical buttons are app controls, disabled controls, or service-only inputs.
5. Accessibility, language, idle timeout, privacy, and data-clearing behavior for the specific deployment.

If these requirements are not supplied by the kiosk-app owner, use the conservative rule: no customer-accessible system controls and no customer data retained across transactions beyond what the app explicitly needs.

## Design review checklist

Use this checklist at the phase gates in the system architecture:

- [ ] Every visible control has an allowed action in the active mode.
- [ ] Every input route has a policy, including gesture, touch, physical button, USB, LAN, reboot, and crash recovery.
- [ ] Kiosk mode cannot reach Personal app selection through ordinary user actions or persisted settings.
- [ ] Maintenance and recovery do not expose a general launcher to customers.
- [ ] Failure messages reveal no credentials, tokens, personal data, or sensitive system details.
- [ ] Required accessibility and deployment-specific customer tasks remain possible.
- [ ] The same changes preserve Personal-mode navigation and app management.

## Design decisions and deferred questions

| Topic | Current decision | Phase |
|---|---|---|
| Mode switching | Build-time deployment choice; no live switching | 2 |
| Kiosk app identity | Firmware-approved stable app ID mapped to a compiled factory | 2–3 |
| Customer escape to launcher | Not permitted | 3–4 |
| General Settings overlay | Not available to ordinary kiosk users | 4 |
| Network provisioning | Deployment-specific narrow function, if required | 4–5 |
| Admin credentials and service entry | No default PIN/web unlock; define from threat model | 5 |
| Missing app / crash loop | Restricted recovery, never Personal launcher | 6 |
| Payment-terminal security claim | Out of scope for Crystal OS dual-mode work | All |
