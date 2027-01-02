# Changelog

All notable changes are recorded here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[Semantic Versioning](https://semver.org/).

## [Unreleased]

### Added

- Design documentation, ADRs 0001–0009 and the delivery plan.
- M0 foundations: ESP-IDF firmware skeleton, portable core with host tests, web UI skeleton,
  read-only `rd5-probe` tool, and the CI and security pipeline.
- `tools/rd5-sim`: Modbus TCP simulator of the DUPLEX 280 and 380 ECV5 units.
- Firmware core (M2): Modbus TCP codec, RD5 register map and alarm table, poll planner,
  unit state model, and a portable Modbus TCP client over BSD sockets. Tested on the host and
  end to end against the simulator in CI.
- Firmware platform layer (M2): NVS configuration with Kconfig development defaults, Wi-Fi
  with reconnect backoff, SNTP, status LED (SK6812), factory-reset button, one polling task per
  unit. The firmware polls both units and shows their health on the LED. Still monitoring-only:
  CI fails if any Modbus write code is linked into the image.
- First run on the ATOM Lite (see docs/research/device-bringup.md).
- HTTPS web server (M2): device-generated ECDSA P-256 certificate, HTTP→HTTPS redirect,
  `atrea.local` (mDNS), sign-in with PBKDF2-SHA256 password hashes, sessions, per-address and
  global brute-force protection, CSRF header check, security headers, read-only REST API
  (`/api/me`, `/api/units`, `/api/units/{id}`, `/api/health`) and an authenticated WebSocket that
  pushes unit snapshots.

- Phone web app (M2): sign-in, dashboard with a card per unit, unit detail, live updates over
  WebSocket with reconnect and polling fallback, light/dark theme, installable. Embedded in the
  firmware (about 11 KB gzipped).

- First-time setup (M2): open access point `Atrea-Setup-XXXX`, setup page with a Wi-Fi scan, admin
  account and unit addresses; a submission only takes effect after the button on the device is
  pressed within 60 seconds (ADR-0011). Factory reset returns to setup mode. If the home Wi-Fi
  hasn't connected 3 minutes after boot, the setup network opens again while the device retries
  (admin fields optional, button still required), and closes once the Wi-Fi connects.
- `tools/soak`: soak-test monitor and report (reboots, free-heap trend, availability).
- Settings page (M2): everyone can change their own password (the current one is required and
  wrong guesses are throttled); admins change the unit addresses (the controller restarts to
  apply them) and manage up to 4 users (add as admin or view only, set a new password, delete).
  Deleting a user or setting their password signs them out everywhere. API: `/api/users`,
  `/api/users/{name}`, `/api/users/{name}/password`, `/api/users/me/password`, `/api/config`.
- `docs/api/openapi.yaml`: the REST API, checked in CI against the routes in the firmware and
  the app (`tools/api-spec`). A role-matrix test checks every signed-in route as anonymous,
  viewer and admin.

- Firmware updates over Wi-Fi (M3, ADR-0012): Settings → Firmware uploads a signed image with a
  progress bar. The controller refuses files that aren't its firmware, other projects' images and
  older versions (unless allowed) before writing, checks the ECDSA signature against the key
  built into the running firmware, and restarts into the new version. A new version keeps itself
  only after 60 s of healthy running and otherwise rolls back within 5 minutes. Signing tools in
  `tools/signing` (key outside the repository); CI images carry a throwaway key.
- Firmware version 0.2.0 (`firmware/version.txt`).
- Settings → Backup (M3): export the unit addresses and time zone to a JSON file and import them
  on a new or reset controller (no Wi-Fi, no accounts in the file). The time zone can now be set
  on the Settings page.
- Diagnostics page (M3, admin): firmware build and slot, reason for the last start, memory,
  Wi-Fi signal, the newest ~100 log lines from RAM, and the last crash (task, PC, backtrace) with
  download and delete of the core dump. API: `/api/diag`, `/api/diag/logs`, `/api/diag/coredump`,
  `/api/config/export`, `/api/config/import`.
- Trusted HTTPS certificate (M3, ADR-0013): `tools/local-ca` creates a small CA on your computer,
  name-constrained to `atrea.local` and private addresses, and `local_ca.py enroll` gives the
  controller a certificate for its own key (the key never leaves it): request from
  `/api/tls/csr`, certificate installed with `PUT /api/tls/certificate` after checks (same key,
  names atrea.local, not a CA, server use). Settings → Certificate shows it and can go back to
  self-signed. The diagnostics page shows the controller's IP address.
- `docs/user-guide.md`: setup, everyday use, the light, trusting the certificate on Android,
  iPhone, Mac and Windows, home-screen app, remote access through a Tailscale subnet router,
  settings, updates, troubleshooting and factory reset.

- **Control of the units (M4, ADR-0006):** admins set power and mode, hand power or mode back to
  the unit's schedule or take manual control, reset the filter interval and acknowledge alarms,
  from the unit page. Off until an admin enables "Allow control" in Settings (never by an import).
  - Every request passes `WritePolicy`: the ADR-0006 allow-list, the power range for the unit's
    fan control, only the modes its configuration offers, no-op suppression, one write per
    register per 10 s and 500 per unit per day. The API checks first against the latest state;
    the unit task checks again right before each write.
  - Changes run as jobs in the unit task between polls, one transaction per 5 s slot: refresh,
    write, set Temporary when the unit runs its schedule, read back until confirmed (90 s
    deadline). `POST /api/units/{id}/power|mode|control-source|filter-reset|alarm-reset`,
    `GET /api/jobs/{id}`.
  - Audit log of the last 50 changes in NVS (`GET /api/audit`, Settings → Change log).
  - Tests: policy tests, job tests against a fake RD5, a randomized test that no request
    sequence writes outside the policy, and an end-to-end test against `rd5-sim`.
- Firmware version 0.3.0.
- **Schedule Mode B1 (M5):** the units run their own weekly programmes; the controller shows
  and adjusts.
  - Unit page → Schedule: per parameter, follows the schedule / temporary change (and when it
    ends) / manual; a link to the unit's web interface, where the programme is edited.
  - Timed changes: power or mode for 30 min to 4 h (`duration_min`, 1–720), then handed back to
    the schedule by the controller (audited as "timer"); without a duration the unit ends the
    change at its schedule's next step. Needs the setting on the schedule.
  - Clock check: the unit's clock against the controller's synced local time, with a warning
    above 2 minutes (the unit's clock drives its programme).
  - Settings → Schedule: who runs the programmes; only the units for now (Mode A comes with M6).
- Firmware version 0.4.0.
- **Schedule Mode A (M6):** this controller can run the weekly programmes (Settings → Schedule →
  This controller; needs "Allow control").
  - Per unit, a heating-season and a non-heating-season week programme, up to 8 switch points a
    day (power and mode); season from the unit, chosen, or by date. Schedule page with a week
    editor, copy to weekdays / all days / the other season / the other unit, and each unit's
    status (applied now, next, overrides). `GET/PUT /api/schedule`.
  - The scheduler takes control (sources to Manual) and applies each switch point through the
    usual control jobs and WritePolicy. Changes from the unit's panel last until the next switch
    point; changes from the app too, or for the chosen duration. No writes without a synced
    clock. Local wall time, so daylight-saving changes apply each point once.
  - Leaving Mode A (or switching a unit's programme off) hands control back to the units' own
    programmes; kept in NVS until done.
  - Tests: model, season and storage tests; the scheduler driving real jobs on a fake RD5 with a
    simulated clock, including both DST changes, a restart mid-day and a two-week run.
- Firmware version 0.5.0.

### Fixed

- Found in the first setup on the device: the "waiting for the button" response (202) was sent as
  "500 Internal Server Error", so the page showed an error instead of the countdown. Status lines
  now come from the tested API, and unknown statuses are logged instead of becoming 500.
- Found in the Wi-Fi fallback test on the device: the network list was empty, because a scan
  can't run while the station is busy retrying. The scan now pauses the retries, waits for the
  station to settle, and logs a failure. The "Reconnect Atrea" form now starts from the saved
  network and unit addresses instead of empty fields.
- `rd5-sim`: the simulated units' clock followed the computer's monotonic clock, which stops
  during sleep, so it fell behind (6 h after a night). At real-time speed it now follows the wall
  clock. Found by the new clock-drift check.
- Restarts the firmware decides on (settings, setup) now close the Modbus connections first.
  Before, the units (like the simulator) kept the dead connection and refused the controller
  for minutes after the restart, because they accept only one Modbus TCP client.

- Found on the device: main-task stack overflow during certificate generation; PBKDF2 cost
  tuned (20,000 iterations took 3.1 s, now 4,000); factory reset now also wipes accounts and the
  TLS key; WebSocket authentication and registration moved to ESP-IDF 5.5's handshake callbacks;
  full certificate fingerprint in the log.

- A unit's failure reason is now reported even before its first successful poll.
- Modbus transport timeouts use the monotonic clock directly (immune to SNTP time changes).
