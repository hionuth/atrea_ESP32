# 06 — Web API and UI

## Implementation status

| Part | Status |
|------|--------|
| HTTPS on 443 with a device-generated ECDSA P-256 certificate, HTTP→HTTPS redirect, `atrea.local` via mDNS | **Done** (M2) |
| Sign-in, sessions, lockout, CSRF header, security headers | **Done** (M2) |
| `/api/auth/login`, `/api/auth/logout`, `/api/me`, `/api/units`, `/api/units/{id}`, `/api/health` | **Done** (M2) |
| WebSocket `/api/ws` | **Done, simplified:** the upgrade is refused without a valid session cookie (pre-handshake check). The server pushes a full `snapshot` right after connecting, when any unit changes (at most once a second) and every 15 s; deltas may come later |
| The PWA | **Done** (M2, read-only): sign-in, dashboard, unit detail, live updates with a polling fallback, light/dark, installable via the manifest. About 11 KB gzipped, embedded in the firmware. No service worker yet (needs a certificate the phone trusts, M3) |
| Setup mode (open access point, button confirmation) | **Done** (M2), see [First-time setup](#first-time-setup) |
| Users API, OTA, control endpoints | Later milestones |

## Transport

- **HTTPS only** on port 443, served by `esp_https_server`. Port 80 only redirects to HTTPS.
- **WebSocket** at `/api/ws` over the same TLS connection, for live state deltas.
- Certificate: the key is generated on the device at first boot (ECDSA P-256) with a self-signed
  certificate for `atrea.local`. `tools/local-ca` replaces it with one from the owner's local CA,
  naming `atrea.local` and the device's IP ([ADR-0013](adr/0013-local-ca-for-the-https-certificate.md)).
  See [07-security.md](07-security.md#transport-security) for how the phone comes to trust it.
- At most **3 open sockets** on the HTTPS server, with least-recently-used purging. mbedTLS uses
  dynamic record buffers to keep each TLS session small (no PSRAM). Keep-alive is on.

## Authentication flow

1. `POST /api/auth/login` `{username, password}` → `200` with a `Set-Cookie: sid=…; HttpOnly;
   Secure; SameSite=Strict; Path=/`, and the user's role.
2. All other `/api/*` calls need the cookie. State-changing calls (`POST/PUT/DELETE`) also need
   the header `X-Requested-With: atrea-ui` as a CSRF defence in depth.
3. `POST /api/auth/logout` ends the session.
4. Sessions: 12 h idle timeout, 7 days absolute. At most 8 sessions, oldest evicted. When a
   password changes, the user's sessions end (a user changing their own keeps the current one,
   with a new cookie); deleting a user ends theirs too.

## REST endpoints

| Method | Path | Role | Purpose |
|--------|------|------|---------|
| POST | `/api/auth/login` | — | Sign in |
| POST | `/api/auth/logout` | any | Sign out |
| GET | `/api/me` | any | Current user and role |
| GET | `/api/units` | viewer | Summary of both units |
| GET | `/api/units/{id}` | viewer | Full `UnitState` |
| GET | `/api/units/{id}/alarms` | viewer | Active alarms and warnings |
| POST | `/api/units/{id}/power` | admin | `{value, duration_min?}` set power (M4); 202 with a job, 200 if already set. `duration_min` (M5): hand back to the schedule after that long |
| POST | `/api/units/{id}/mode` | admin | `{value: mode name, duration_min?}` set mode (M4, M5) |
| POST | `/api/units/{id}/control-source` | admin | `{parameter: power\|mode, source: manual\|schedule}` |
| POST | `/api/units/{id}/filter-reset` | admin | Write `C10007` |
| POST | `/api/units/{id}/alarm-reset` | admin | Write `C10005` |
| GET | `/api/jobs/{id}` | viewer | A control job's state: running, succeeded, failed, rejected (with the reason) |
| GET/PUT | `/api/schedule` | viewer/admin | Mode A programmes and each unit's scheduler status (M6), see [05](05-scheduling.md) |
| POST | `/api/schedule/override` | admin | Timed override |
| GET | `/api/audit` | admin | Audit log: the newest control actions (who, unit, old → new, result) |
| GET/PUT | `/api/config` | admin | Device config: Wi-Fi network name (read-only), unit addresses and time zone; a change restarts the controller |
| GET | `/api/config/export` | admin | Download the settings (unit addresses, time zone; no Wi-Fi, no accounts) |
| POST | `/api/config/import` | admin | Apply an export (restarts the controller) |
| GET/POST | `/api/users` | admin | List users, add a user (at most 4; "me" is reserved) |
| DELETE | `/api/users/{name}` | admin | Delete a user (not yourself, so an admin always remains) |
| PUT | `/api/users/{name}/password` | admin | Set another user's password |
| PUT | `/api/users/me/password` | any | Change own password (needs the current one; throttled like sign-in) |
| POST | `/api/ota` | admin | Upload signed firmware image |
| GET | `/api/health` | viewer | Health and version |
| GET | `/api/tls` | admin | The HTTPS certificate in use |
| GET | `/api/tls/csr` | admin | Certificate request for the device key (for `tools/local-ca`) |
| PUT/DELETE | `/api/tls/certificate` | admin | Install a certificate for the device key / go back to self-signed (restarts) |
| GET | `/api/diag` | admin | Controller details and the last crash's summary |
| GET | `/api/diag/logs` | admin | Log ring buffer (text) |
| GET/DELETE | `/api/diag/coredump` | admin | Download or delete the last core dump |

- Control calls are checked against the latest unit state first (refusals come back at once with
  the reason) and return **202** with a `job_id`; the app follows it at `GET /api/jobs/{id}`. The
  firmware never blocks an HTTP request on Modbus I/O. Each unit's JSON has `controls`: whether
  control is enabled, the power range for its fan control and the modes it offers; and (M5)
  `host`, `overrides` (seconds until timed changes end) and `clock_drift_s`.
- Errors use `application/problem+json` (`type`, `title`, `detail`).
- Request bodies are capped at 8 KB (OTA excepted). JSON is parsed with a bounded parser.
- The API is versioned as a whole with the firmware. The routes that exist are described in
  [`docs/api/openapi.yaml`](api/openapi.yaml); CI (`tools/api-spec`) fails if it and the firmware
  or the app disagree. The table above also lists routes planned for later milestones.

## WebSocket messages

```json
{"type":"snapshot","units":[{…UnitState…},{…}]}
{"type":"delta","unit":1,"path":"sensors.t_sup","value":19.4,"ts":1767225600}
{"type":"link","unit":2,"online":false,"since":1767225500}
{"type":"job","id":"j17","status":"ok"}
{"type":"alarm","unit":1,"id":"D11122","active":true,"severity":"U"}
```

The server sends a snapshot on connect, then deltas. The client sends `{"type":"ping"}` every
30 s, and the server drops idle sockets after 90 s.

## The PWA

| Aspect | Choice |
|--------|--------|
| Stack | TypeScript + [Preact](https://preactjs.com/) + Vite, no CSS framework (small hand-written CSS). Preact JSX via `tsconfig.json`, without `@preact/preset-vite`. No inline scripts or styles, so the strict CSP holds (a test checks rendered components; the module-preload polyfill is off) |
| Routing | Hash routes (`#/`, `#/unit/1`), so the device needs no server-side routes |
| Embedding | `npm run build`, then `node scripts/embed.mjs` writes `firmware/components/webui/generated/assets.cpp` (git-ignored): each file gzipped, content-hashed `/assets/*` cached as immutable, the rest `no-cache`. CI passes it from the web job to the firmware job and fails if the placeholder was embedded instead |
| Size budget | ≤ 150 KB gzipped total, embedded in the firmware image and served with `Content-Encoding: gzip` and long-cache hashed filenames |
| Install | Web App Manifest, so it can be added to the home screen. Service worker for an app-shell cache, which needs a trusted HTTPS certificate on the phone |
| Offline | Shows "device unreachable" with the last known state. No offline control |
| Themes | Light and dark, follows the system setting |
| Accessibility | Large touch targets, works at 320 px width |

### Screens

1. **Sign in**
2. **Dashboard:** one card per unit with mode, power, the supply/outdoor/indoor temperatures,
   season, link status and an alarm badge.
3. **Unit detail:** all temperatures, airflow, control source per parameter, alarm list, filter
   status. In phase 2, power slider (range from the fan-control method) and mode picker (only
   allowed modes).
4. **Schedule** (phase 3): mode A/B selector, season source, week editor for each season and
   unit, overrides.
5. **Settings:** units (name, IP), time and NTP, users, certificate, firmware update,
   diagnostics, export/import.

## First-time setup

Decided in [ADR-0011](adr/0011-setup-access-point-with-button-confirmation.md).

1. A new or factory-reset device (no Wi-Fi settings or no account) starts in **setup mode**: an
   **open** access point `Atrea-Setup-XXXX`. The LED breathes blue, and the serial console repeats
   the network name and address every 30 s.
2. On the phone, join that network and open `https://192.168.4.1`. The setup page asks for the
   home Wi-Fi (chosen from a scan, or typed), the admin account and the two unit addresses. A
   notice says the button must be pressed within 60 seconds after tapping **Save**.
3. **Save** sends `POST /api/setup`. The device validates it and holds it as pending (202). The LED
   blinks fast white, and the page counts down while it polls `GET /api/setup/confirmation`.
4. **Pressing the button** within 60 s stores the configuration and the admin account and restarts
   the device onto the home Wi-Fi. Without a press nothing is saved. While a submission waits,
   others are refused (409).
5. Reconnect the phone to the home Wi-Fi and open `https://atrea.local`.

**Wi-Fi fallback.** If the home Wi-Fi has never connected 3 minutes after boot, the same setup
network opens while the device keeps retrying (`/api/setup/status` then reports
`"accounts_exist": true`). The page is titled "Reconnect Atrea" and starts from the saved network
and unit addresses; the Wi-Fi password has to be entered again. The admin fields may be left
empty to keep the existing account. Because the setup network is open, the saved settings it
offers never include a password or the admin user name. The button confirmation still applies. The setup network
closes as soon as the home Wi-Fi connects.

Setup API (setup mode only; `/api/setup/status` always answers):

| Method | Path | Purpose |
|--------|------|---------|
| GET | `/api/setup/status` | `{"mode":"setup"}` or `{"mode":"normal"}`, so the app shows setup or sign-in |
| GET | `/api/setup/networks` | Scanned Wi-Fi networks, strongest first |
| POST | `/api/setup` | Submit; 202 waiting, 400 invalid (with the reason), 409 another submission waiting |
| GET | `/api/setup/confirmation` | `idle`, `waiting` (with seconds left), `confirmed`, `expired` |
| GET | `/api/setup/saved` | Wi-Fi fallback only: the saved network name and unit addresses (no passwords, no user names) |

> Alternative under consideration: BLE provisioning through Espressif's app. Rejected for now,
> because it adds the BLE stack (RAM/flash) for a one-time step.
