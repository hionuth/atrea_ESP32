# 10 — Open questions and risks

## Open questions

| ID | Question | How it gets answered | Milestone |
|----|----------|----------------------|-----------|
| Q1 | Is the Atrea index sent as the raw Modbus PDU address (e.g. 10700 for `H10700`), or is there a −1 offset? | Probe both variants (read-only) | M1 |
| Q2 | Fan-control method `H10510` on each unit, and so the meaning and scale of power values (plain 0–100 vs ×100) | Probe | M1 |
| Q3 | Does RD5 really accept only one Modbus TCP connection? What happens to a second client (refused, or kicks the first)? | Probe with two clients | M1 |
| Q4 | Does the 5 s rule apply to single-register requests too? | Timed probe runs | M1 |
| Q5 | Which register shows bypass damper state (`H10205` "SB" candidate, `C10205`/`C10207`)? Do our units report airflow (`I11600–I11603`)? | Probe while forcing bypass from the Atrea web UI | M1 |
| ~~Q6~~ | ~~ATOM Lite chip revision ≥ v3.0?~~ **Answered: ESP32-PICO-D4 revision v1.1**, so Secure Boot V2 isn't possible on this unit (see [07](07-security.md#firmware-integrity)) | — | — |
| Q7 | Sentinel values for disconnected sensors on our units (126.0 / 127.0 °C?) | Probe | M1 |
| ~~Q8~~ | ~~Public or private repository?~~ **Resolved: public** ([ADR-0009](adr/0009-license-and-visibility.md)) | — | — |
| ~~Q9~~ | ~~Project license?~~ **Resolved: Apache-2.0** ([ADR-0009](adr/0009-license-and-visibility.md)) | — | — |
| Q10 | Is the weekly programme reachable and writable through the RD5 web interface? | Spike S2 (backlog) | after M6 |
| Q11 | Can Tailscale Serve on your subnet-router host proxy HTTPS to a LAN IP (clean certificate for remote use)? | Try on your setup | M3 |
| Q12 | Does writing `H10708` and the source registers wear the unit's non-volatile memory? Atrea documents no limit | Ask Atrea support. Until then the write budget applies | M4 |
| Q13 | Meaning of `C10509` (needed for mode 3 availability) | Probe and Atrea full table | M4 |
| Q14 | How does the unit answer reads of undocumented addresses, invalid values and writes outside the "normal control" set (exception codes, or silent acceptance)? | Probe reads in M1. Invalid writes only in M4, on registers from the allow-list | M1/M4 |
| Q16 | After an ESP32 reset, the old TCP connection is left half-open on the unit. How long until the RD5 drops it and accepts a new client (idle timeout, TCP keepalive)? Found on the device against the simulator, where it blocked reconnects for 5 minutes | Reset the ESP32 while polling a real unit and time the reconnect | M1 |
| Q15 | At which averaged outdoor temperature does automatic season switching (`H11401 = 2/3`) change season? | Unit web UI settings | M5 |

## Risks

| ID | Risk | Likelihood | Impact | Mitigation |
|----|------|-----------|--------|------------|
| R1 | Register map or behaviour differs on our firmware versions | Medium | High | M1 probe before any design is locked. Simulator seeded from real data |
| R2 | ESP32 monopolises the single Modbus connection, blocking any future second client | High (if Q3 holds) | Low | Documented. The ESP32 releases the connection on a configurable "maintenance" toggle |
| R3 | A bug writes a wrong value to a unit | Low | High | Write allow-list, range checks, read-back, rate limiting, property tests, no writes at all until M4 |
| R4 | Writes wear the unit's memory | Unknown | Medium | Write only on change, daily budget, Q12 |
| R5 | TLS RAM use without PSRAM causes instability | Medium | Medium | Cap sessions, measure heap in the soak test, Tailscale Serve fallback |
| R6 | Mode A schedule stops when the ESP32 is down | Medium | Low | Units hold the last setting. Mode B is available when resilience matters more |
| R7 | Phone doesn't trust the self-signed certificate, so no PWA install or service worker | High | Low | Local CA tool and guide. Works without a service worker anyway |
| R8 | Other LAN devices can control the units directly via Modbus (no auth in the protocol) | Medium | Medium | Recommended firewall or VLAN rule ([07](07-security.md#residual-risk-modbus-itself)) |
| R9 | Spike S2 relies on an undocumented, possibly deprecated web interface | High | Low | Time-boxed spike with a go/no-go ADR. B1 works regardless |
| R11 | A half-open connection after an ESP32 reset blocks the single Modbus slot until the RD5 times it out (Q16) | High | Medium | Monitor keeps retrying with backoff (max 60 s) and recovers by itself. Restarts the firmware decides on (settings, setup, later OTA) close the connections first, so the unit frees the slot at once (measured on the simulator: back online 3 s after the restart, instead of 5 min). Power loss and crashes still leave the connection half-open |
| R12 | Control (M4) writes to registers whose addressing (Q1) and power scale (Q2) are only confirmed on the simulator so far | High | High | "Allow control" is off by default and stays off until the read-only probe on the real units confirms Q1 and Q2; then one power change per unit is checked in the Atrea web UI and on the CP-Touch (M4 acceptance) before relying on it |
| R10 | Losing the firmware signing key | Low | Medium (L1) / High (L2) | Offline backup of the key in two places. Documented recovery |
