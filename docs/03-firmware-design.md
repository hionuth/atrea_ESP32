# 03 — Firmware design

## Platform

| Item | Choice |
|------|--------|
| SDK | ESP-IDF **v5.5.7**, C++17 ([ADR-0002](adr/0002-custom-firmware-esp-idf.md)). Upgrades go through a PR with a full CI run |
| Build | `idf.py` / CMake. Pinned ESP-IDF version in CI through the official `espressif/idf` container |
| Target | `esp32` (ESP32-PICO-D4 on the ATOM Lite) |
| RTOS | FreeRTOS (part of ESP-IDF) |

### ATOM Lite hardware used

| Resource | Use |
|----------|-----|
| SK6812 RGB LED (GPIO27) | Status indication (see below) |
| Button (GPIO39) | Short press: show status. 10 s hold at boot: factory reset (wipes Wi-Fi and accounts) |
| USB-C | Power, serial console, first flash |

> The GPIO numbers come from M5Stack's published pinout. They are checked during M1 bring-up.

### Status LED

| Colour / pattern | Meaning |
|------------------|---------|
| Blue, breathing | Setup mode (soft-AP active) |
| Green, steady | Both units online, no alarms |
| Yellow, steady | A warning (`U`) on any unit, or one unit offline |
| Red, blinking | An alarm (`A`) on any unit, or both units offline |
| Purple | OTA update in progress |

## Source layout (planned)

```
firmware/
  main/                    app_main, task wiring
  components/
    core/                  portable C++ — no ESP-IDF includes, no exceptions, no heap in hot paths
      modbus/              MBAP framing, PDU encode/decode, strict response validation   (M2 ✓)
      rd5/                 register map, enums, alarm table, temperature decoding        (M2 ✓)
      poll/                batch definitions and the slot planner                        (M2 ✓)
      model/               UnitState, decoding per batch, freshness, link health         (M2 ✓)
      scheduler/           weekly programs, season selection, Mode A/B logic
      policy/              write allow-list, ranges, rate limiter
    transport/             Modbus TCP client over BSD sockets (POSIX host / lwIP)       (M2 ✓)
    app/                   (in core) UnitMonitor polling loop with backoff, health aggregation (M2 ✓)
    platform/              ESP-IDF layer: NVS config, Wi-Fi, SNTP, status LED, button,
                           state store, one task per unit                              (M2 ✓)
    http/, auth/, ota/     esp_https_server + REST/WebSocket, sessions and lockout, OTA (to come)
  test/host/               GoogleTest suites for components/core
web/                       PWA source (TypeScript), built and embedded into firmware
tools/
  rd5-sim/                 Python Modbus TCP simulator of both units (CI + local dev)
  rd5-probe/               Python read-only probe to check the register map on the real units
```

## Tasks

| Task | Priority | Stack | Responsibility |
|------|----------|-------|----------------|
| `modbus_u1`, `modbus_u2` | medium | 6 KB | One per unit: keep the TCP connection, run poll batches and queued writes, enforce spacing |
| `scheduler` | medium | 4 KB | Wake every minute (and on config or season change), work out the intended setpoints, enqueue writes (Mode A) or overrides (Mode B) |
| `httpd` | medium | 8 KB | esp_https_server worker: REST, WebSocket, static assets |
| `ws_push` | low | 4 KB | Send state deltas to subscribed WebSocket clients |
| `led` | low | 2 KB | LED patterns from the aggregate health |
| system | — | — | Wi-Fi and event loop, SNTP, task watchdog |

Tasks talk through FreeRTOS queues and a mutex-protected state model. There are no shared mutable
globals outside the model. The stack sizes are starting estimates, tuned with
`uxTaskGetStackHighWaterMark` during M2.

## Modbus client and poll planner

- **One persistent TCP connection per unit.** Connect timeout 3 s, response timeout 2 s.
  On failure, reconnect with exponential backoff (1 s up to 60 s, with jitter).
- **Transaction IDs** rise per connection. A response that doesn't match the request's
  transaction ID or function code is discarded, and the connection is reset.
- **Spacing rule:** the planner keeps **≥ 5 s between batches** to the same unit (Atrea RD5
  requirement for multi-register requests). Both units are polled in parallel, because the rule
  applies to each unit.
- **Poll groups** (register lists in [04-modbus-interface.md](04-modbus-interface.md#poll-groups)):

  | Group | Content | Interval |
  |-------|---------|----------|
  | G1 | Control sources and values in effect (H10700–H10707) | 20 s |
  | G2 | Temperatures (I10211–I10215) | 20 s |
  | G3 | Season, averaged T-ODA, airflow, fan outputs (3 batches) | 90 s |
  | G4 | Alarms and warnings (D11100–D11184, in two batches) | 60 s |
  | G5 | Configuration (H10510, H10501, H10503, H10507, H10515, H11700, C10508, C10509, H11800), unit clock | at connect + every 6 h |

  The planner is a slot scheduler: one batch per slot, slots ≥ 5 s apart, so at most 12 batches
  a minute per unit. The groups above use about 10, leaving room for writes. A pending write
  takes the next free slot ahead of polling.
- **Fixed-rate scheduling:** a batch's next run counts from when it was *due*, not when it ran,
  so waiting for a free slot doesn't stretch intervals. A batch that falls a whole interval
  behind restarts from now.
- **Spacing survives reconnects:** the 5 s rule applies to the unit, so `reset()` after a
  reconnect keeps the time of the last slot. (Found by the simulator integration test: a second
  client process starting right after the first broke the rule.)
- **Write jobs** go through the write policy (below), then run as *write, then (if needed)
  control-source write, then read-back* in separate slots. A job has a 30 s deadline, after which
  it is reported as failed.

## Write policy (unit-safety layer)

All writes, whether from the API or the scheduler, pass through one `WritePolicy`:

1. **Allow-list.** Only these may be written: `H10700–H10703`, `H10708–H10711`, `C10005`,
   `C10007`. Anything else is rejected in code. Service parameters are never written
   ([ADR-0006](adr/0006-write-allow-list.md)).
2. **Range validation** depends on the unit configuration read in G5. For example, power 12–100
   (or 0 = off) when `H10510 = 0`. Modes are checked against the mode-availability table.
3. **No-op suppression.** Skip the write if the value in effect already equals the target.
4. **Rate limiting.** At most 1 write per register every 10 s, and a daily budget per unit
   (default 500 writes, configurable). Going over the budget blocks writes and raises a warning.
5. **Read-back.** A write only counts as successful once the "in effect" register shows the new
   value.

## State model

```text
UnitState {
  id, name, ip
  link:        { online, last_ok_ts, consecutive_failures, last_error }
  config:      { fan_control_method, orientation, heater, cooler, temp_control, circ_damper, vav, bypass_fitted }
  control:     { source[power|mode|temp|zone] (Manual|Schedule|Temporary),
                 power, mode, temperature, zone }            // "in effect" values H10704–H10707
  sensors:     { t_oda, t_sup, t_eta, t_eha, t_ida, t_oda_avg }  // °C, null if not connected
  airflow:     { sup_req, eta_req, sup_act, eta_act }        // m³/h, null if not supported
  outputs:     { m1_v, m2_v }
  season:      Heating | NonHeating
  alarms:      set<AlarmId>  // with severity A / U
  clock:       unit date/time
  freshness:   per group timestamp
}
```

- Each field has a timestamp. The UI greys out values older than 3 × their poll interval.
- Change detection produces small deltas for WebSocket clients.

## Storage (NVS)

Encryption of NVS requires flash encryption on this chip (hardening level L2, see
[07-security.md](07-security.md#firmware-integrity)). The "Encrypted" column applies from L2 on.

| Namespace | Content | Encrypted (L2) |
|-----------|---------|-----------|
| `wifi` | SSID, passphrase | yes |
| `auth` | users (name, role, PBKDF2 hash, salt, iterations), session signing key | yes |
| `tls` | device private key and certificate | yes |
| `units` | name, IP, port, unit id for each unit | yes (whole NVS) |
| `sched` | mode A/B setting, weekly programmes, season source | yes |
| `audit` | ring of the last ~200 control events | yes |

NVS encryption uses the ESP-IDF NVS encryption scheme (HMAC- or flash-encryption-based,
depending on the hardening level chosen in [07-security.md](07-security.md)). The config has a
`schema_version` with forward migrations.

## Partition table (4 MB)

| Name | Type | Size | Notes |
|------|------|------|-------|
| nvs | data/nvs | 24 KB | configuration |
| nvs_keys | data/nvs_keys | 4 KB | NVS encryption keys |
| otadata | data/ota | 8 KB | |
| phy_init | data/phy | 4 KB | |
| ota_0 | app | 1.75 MB | firmware + embedded web assets |
| ota_1 | app | 1.75 MB | |
| coredump | data/coredump | 64 KB | post-mortem crash analysis |

Sizes are final once the first build gives real numbers. The web bundle target is ≤ 150 KB gzipped.

## OTA and recovery

- Upload a signed image through the web UI (admin only, `POST /api/ota`). The header is checked
  before writing, the signature before the boot partition is switched
  ([ADR-0012](adr/0012-signed-ota-without-secure-boot.md)). Before restarting, the unit tasks
  close their Modbus connections, as for every restart the firmware decides on.
- **Rollback:** the new image marks itself valid after a self-test (home Wi-Fi and HTTPS server
  up for 60 s in a row). If it crashes first, the bootloader rolls back on the next reset; if it
  isn't valid 5 minutes after boot, it rolls back itself. The LED is purple during an upload.
- **Anti-rollback** (optional, eFuse-based) is covered in the security hardening levels.
- **Factory reset** via the button wipes the `wifi`, `auth`, `tls` and `sched` namespaces. It
  keeps the firmware.

## Time

- SNTP (`pool.ntp.org` for now, a second server configurable later), and a POSIX TZ string
  (default `EET-2EEST,M3.5.0/3,M10.5.0/4`, Romania; configurable).
- If the clock hasn't synced since boot, Mode A keeps the last known setpoints and raises a
  warning. It never acts on a wrong clock.
- The unit clock (`I0x0004–0x0009`) is shown in the UI, and drift from ESP32 time is flagged.
  This matters for Mode B, where the unit's own clock drives the schedule.

## Logging and diagnostics

- In-RAM ring buffer of the newest log output (8 KB, about 100 lines since boot), available to
  admins at `/api/diag/logs`. Every `ESP_LOGx` line is copied into it (the serial port still gets
  it too); colour codes are dropped. No secrets are logged (see
  [07-security.md](07-security.md#secure-coding-rules)).
- `/api/diag` (admin): firmware version, build ID (ELF SHA-256 prefix), running slot, reason for
  the last start, memory (free, lowest, largest block), task count, Wi-Fi signal, clock sync, and
  a summary of the last crash (task, PC, backtrace).
- A core dump to flash on panic (ELF, `coredump` partition), downloadable from diagnostics
  (`GET /api/diag/coredump`) and readable with `idf.py coredump-info` and the matching build;
  deleted with `DELETE /api/diag/coredump`.
- `/api/health` (any user): uptime, free heap, Wi-Fi RSSI, link state per unit, firmware version.
- Audit log of control actions (user, unit, register, old → new, result) in NVS: comes with
  control (M4).
