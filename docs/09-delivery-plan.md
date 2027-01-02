# 09 — Delivery plan

The work is split into milestones that each end in something usable and tested. Phase 1
(monitoring) gets to a fully operated release **before** any write to the units exists.
Sizes are relative effort (S ≈ 1–2 days, M ≈ 3–5 days, L ≈ 1–2 weeks of focused work).

## Status at a glance (2027-01-02)

| Milestone | State | What's left |
|-----------|-------|-------------|
| M0 Foundations | Done (PR #1) | The deliberate-failure PR for the checks |
| M1 Discovery | Simulator and ATOM Lite bring-up done | Read-only probe of both units, waiting for Modbus TCP to be enabled |
| M2 Monitoring | Done on the simulator (PRs #3–#10) | 72 h soak test on the real units |
| M3 Operations | OTA, diagnostics, backup, local CA, user guide done (PRs #11–#13) | Security checklist, TLS scan, L2 decision (parked) |
| M4 Power control | Done on the simulator (PR #14) | Check on the real units |
| M5 Mode B1 | Done on the simulator (PR #15) | Check on a real unit |
| M6 Mode A | Done on the simulator (PR #16) | 7-day run on the real units |
| S2 / M7 | Deferred | — |

Everything that is left apart from M0 and M3 needs the real units.

## Roadmap

```mermaid
flowchart LR
    M0[M0 Foundations] --> M1[M1 Discovery + bring-up]
    M1 --> M2[M2 Monitoring MVP<br/>v0.1]
    M2 --> M3[M3 Operations + hardening<br/>v1.0 = Phase 1]
    M3 --> M4[M4 Power control<br/>v1.1 = Phase 2]
    M4 --> M5[M5 Schedule Mode B1<br/>v1.2]
    M5 --> M6[M6 Schedule Mode A<br/>v1.3 = Phase 3]
    M6 -. backlog .-> S2[Spike S2 → M7 Mode B2<br/>later, conditional]
    M3 -. decision .-> L2{{Hardening L2?}}
```

## Your tasks (outside the code)

| When | Task |
|------|------|
| Before M1 | Enable **3.15.1 Modbus TCP = YES** on both units (RD5 web UI, service settings). **Pending**: needs an installer |
| Before M1 | DHCP reservations for both units and, later, the ESP32. Send me the two unit IPs (**done**: addresses known, kept out of the repository) |
| Before M1 | Note the RD5 firmware version of each unit (web UI) |
| M1 | Run the read-only probe script from your laptop against each unit (it reads, never writes) |
| M3 | Decide on the certificate option (local CA recommended) and install it on your phone (**decided**: local CA, [ADR-0013](adr/0013-local-ca-for-the-https-certificate.md)) |
| M3 | Optional: router firewall or VLAN rule limiting TCP 502 to the ESP32 ([07](07-security.md#residual-risk-modbus-itself)) |
| Later (spike S2) | Record a browser HAR while editing one schedule interval in the RD5 web UI |

---

## M0 — Foundations (S–M) — *done*

**Goal:** an empty but fully wired repository. Every later change lands through a green pipeline.

Deliverables:

- Repository layout from [03-firmware-design.md](03-firmware-design.md#source-layout-planned):
  `firmware/` (ESP-IDF hello-world app), `web/` (Vite + Preact skeleton), `tools/`,
  `firmware/test/host/` (GoogleTest skeleton).
- `.clang-format`, `.clang-tidy`, `.editorconfig`, `.gitignore`, `pre-commit` config.
- GitHub Actions workflows from [08-ci-and-quality.md](08-ci-and-quality.md), each passing on the skeleton.
- Dependabot config, `SECURITY.md`, `CONTRIBUTING.md`, license file.
- Branch protection on `main` (manual step, documented).

Acceptance:

- [ ] A PR with a deliberate format violation, a planted fake secret, and a known-vulnerable npm
      package each fails the matching check (then reverted). Not run yet; the checks have since
      caught real findings in every milestone.
- [x] The firmware skeleton builds in CI and the artefact is downloadable (`firmware-<sha>`).
- [x] Branch protection on `main`: PRs and the required status checks.

## M1 — Discovery and hardware bring-up (M) — *bring-up done; unit probe waiting for Modbus TCP*

**Goal:** remove the biggest unknowns before building on them.

Deliverables:

- **Spike S1 — register map check.** `tools/rd5-probe` (Python, read-only by construction:
  the tool has no write functions at all) reads every register group from
  [04-modbus-interface.md](04-modbus-interface.md) and writes a report. The findings go in
  `docs/research/unit-probe-results.md` and close the **(verify)** marks, covering:
  - addressing offset (index used as PDU address?)
  - `H10510` fan-control method and the power scale on both units
  - temperature sentinels, airflow support, bypass candidate `H10205`
  - single-connection behaviour and whether single-register reads are exempt from the 5 s rule
- `tools/rd5-sim`: Modbus TCP simulator of both units. **Delivered early** (while waiting for
  Modbus access), with the one-connection and 5 s rules, Atrea's control-source behaviour, and the
  accept-then-close behaviour of a unit with Modbus disabled. In M1, its assumptions
  ([tools/rd5-sim/README.md](../tools/rd5-sim/README.md#assumptions-to-replace-with-real-data-m1))
  are replaced with probe results.
- ESP32 bring-up: flash over USB, Wi-Fi STA with hard-coded dev credentials (dev build only,
  never committed), LED driver, button, serial log. Read and record the **chip revision**.

Acceptance:

- [ ] Probe report for both units committed, and the register doc updated.
- [x] ATOM Lite connects to Wi-Fi and shows LED states. Chip revision recorded (ESP32-PICO-D4
      v1.1, [device-bringup.md](research/device-bringup.md)).

## M2 — Monitoring MVP, release v0.1 (L) — *done on the simulator; soak test on the real units pending*

**Goal:** both units visible live on the phone, behind sign-in.

Deliverables:

- Core: Modbus TCP codec, RD5 decoders and alarm table, poll planner, state model. Unit-tested
  on the host, integration-tested against `rd5-sim`. **Done** (portable core and socket
  transport, end-to-end test against the simulator in CI).
- Platform: per-unit Modbus tasks with reconnect and backoff, NVS config, SNTP, status LED,
  factory-reset button. **Done**, and running on the ATOM Lite. NVS encryption moves to the
  L2 decision in M3, because the ESP32 needs flash encryption for it.
- HTTPS server with a self-signed certificate, authentication (users, roles, lockout, sessions),
  REST endpoints for read-only use, WebSocket updates. **Done** (snapshots rather than deltas for
  now; first admin from the dev config until the setup access point exists).
- First-time setup via soft-AP (Wi-Fi, admin account, unit IPs). **Done:** open access point with
  button confirmation (ADR-0011).
- PWA: sign-in, dashboard, unit detail (read-only), settings (units, users). **Done**, with live
  updates; settings page with own password, unit addresses and user management.
- `docs/api/openapi.yaml`. **Done**, checked against the firmware and app routes in CI.

Acceptance:

- [x] Covers F1.1–F1.7 and F4.1–F4.2 (against the simulator; F1.3–F1.5 to be confirmed by the
      unit probe).
- [ ] **72 h soak test** on the real units: no reset, free heap stable (no downward trend),
      poll success > 99 %. Recovers by itself from unplugging a unit's network cable and from a Wi-Fi reboot.
- [x] Viewer/admin authorisation matrix test passes (`SettingsTest.RoleMatrix`).
- [x] The ESP32 issues no Modbus write function codes at all in this release (checked by a test
      against the simulator, which logs and fails on any write).

## M3 — Operations and hardening, release v1.0 (M) → **Phase 1 complete** — *features done; security checklist and L2 decision parked*

Deliverables:

- Signed OTA upload with rollback and self-test. Local signing procedure documented. **Done**
  ([ADR-0012](adr/0012-signed-ota-without-secure-boot.md)).
- Diagnostics: health endpoint, log buffer, core dump download. **Done** (diagnostics page). The
  audit log came with M4.
- Config export and import. Factory reset. **Done** (Settings → Backup; factory reset with the
  button since M2).
- `tools/local-ca` and the user guide (`docs/user-guide.md`): install, setup, phone
  certificate, Tailscale access, troubleshooting. **Done**
  ([ADR-0013](adr/0013-local-ca-for-the-https-certificate.md)).
- Security test checklist from [07-security.md](07-security.md#security-testing-before-each-release) run and recorded.
  **Parked** by the owner until the features are done.
- **Decision point** (parked with the checklist): hardening level L2 (Secure Boot V2 and flash encryption) based on the chip
  revision. Recorded in an ADR.

Acceptance:

- [x] OTA rejects unsigned, wrong-project and downgrade images. A bad image rolls back. (On the
      ATOM Lite: unsigned, wrong-key and older images refused; a self-test failure rolled back.
      Wrong-project images: host tests.)
- [ ] Security checklist passed. TLS scan shows no weak protocols or ciphers.

## M4 — Power control, release v1.1 (M) → **Phase 2 complete** — *done on the simulator; real-unit check pending*

Deliverables:

- `WritePolicy` with allow-list, ranges from `H10510`, mode availability, no-op suppression,
  rate limiting and daily budget ([ADR-0006](adr/0006-write-allow-list.md)).
- Async job system: write, control-source handling (`2` = Temporary when on schedule),
  read-back, deadline.
- API and UI: power slider, mode picker (allowed modes only), switch a parameter to
  Manual/Schedule, filter reset, alarm reset. Audit entries.
- Simulator extended to model control sources and the schedule/temporary behaviour.

Acceptance:

- [x] Covers F2.1–F2.6 (power, mode, read-back, audit log, filter reset, alarm reset).
- [x] Property-based tests: no sequence of API calls can produce a write outside the allow-list or
      range (`ControlJob.NoSequenceOfRequestsWritesOutsideThePolicy`).
- [ ] On the real units: a power change shows in the Atrea web UI and on the CP-Touch, and the
      read-back confirms it, in both Manual and Schedule source states.

## M5 — Schedule Mode B1, release v1.2 (M) — *done on the simulator; real-unit check pending*

Deliverables:

- `schedule.mode` setting, with B as the default. **Done** (`schedule_mode`: `unit`, and
  `controller` since M6).
- Mode B1: show control source and value in effect, temporary override with optional ESP32-tracked
  expiry, "resume schedule", link to the unit's web UI for editing
  ([05-scheduling.md](05-scheduling.md#b1-available-from-phase-3)).
- Clock check: unit clock against ESP32 time, with a drift warning.

Acceptance:

- [ ] Temporary override ends at the unit's next interval (or at the ESP32 expiry), confirmed on a real unit.

## M6 — Schedule Mode A, release v1.3 (L) → **Phase 3 complete** — *done on the simulator; real-unit run pending*

Deliverables:

- Scheduler core: week programmes for each season and unit, season sources (Unit / Manual /
  Dates), switch-point evaluation, external-override detection, timed overrides. Host-tested
  with a simulated clock, including DST changes.
- Taking and giving back control (sources to 0 or 1) when switching modes, with confirmation in the UI.
- Week editor UI, copy helpers, overrides.

Acceptance:

- [x] Covers F3.1–F3.4.
- [x] Simulated 14-day run (accelerated clock) with the writes matching the expected trace,
      including DST changes and a reboot mid-day (`UnitScheduler.TwoWeekRunMatchesTheProgramme`,
      `DaylightSavingChangesApplyEachPointOnce`; host test against a fake RD5 rather than
      `rd5-sim`, whose clock can't be driven from the firmware's side).
- [ ] 7-day real-world run in Mode A with no missed switch points, and the write budget well
      below its limit.

## Backlog — Spike S2 and M7 Mode B2 (deferred)

Deferred by the owner on 2027-01-01. Picked up after phase 3 if wanted. **Spike S2** (time-boxed
to 2 days): can the unit's weekly programme be read and written through the RD5 web interface?
The outcome is recorded as an ADR (go/no-go). If go, **M7** would edit the units' own weekly programmes from the ESP32 UI, with a backup of the existing
programme before the first write and an explicit "sync to unit" action. Scope set by the S2 ADR.

---

## Release and versioning

- Semantic versioning. Tags `vX.Y.Z` trigger the release workflow (unsigned build and SBOM).
  The image is signed locally and attached.
- `CHANGELOG.md` kept in the Keep a Changelog format.
- Each release's notes list the Modbus registers it may write (empty for v0.x and v1.0).

## Critical path and main risks

The critical path is M1 → M2 → M4. The biggest risks are:

1. The register map differs on our units' firmware. **Mitigation:** M1 probe first.
2. RD5 connection or spacing behaviour limits refresh rate. **Mitigation:** measured in M1, and the planner is configurable.
3. TLS memory pressure without PSRAM. **Mitigation:** cap sessions at 2, measure in M2, fall back
   to the Tailscale Serve front end if needed.

The full list is in [10-open-questions.md](10-open-questions.md).
