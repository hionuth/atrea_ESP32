# 01 — Requirements

## Context

The house has two Atrea DUPLEX heat-recovery ventilation units, both with RD5 control and both
connected by Ethernet to the home LAN:

| Unit | Model | Control |
|------|-------|---------|
| Unit 1 | DUPLEX 280 ECV5 | RD5 |
| Unit 2 | DUPLEX 380 ECV5 | RD5 |

The goal is a single standalone device, an M5Stack ATOM Lite (ESP32), that monitors and
controls both units from a phone.

## Constraints

- **C1** Standalone: no Home Assistant, no cloud service, no MQTT broker required.
- **C2** Connect to the units over **Modbus TCP** (port 502), which is Atrea's documented integration interface.
- **C3** Access from home Wi-Fi. Remote access only through the existing Tailscale network, never
  by exposing the device to the internet.
- **C4** Custom firmware (see [ADR-0002](adr/0002-custom-firmware-esp-idf.md)).
- **C5** Source on GitHub, with CI including SAST and vulnerability checks.
- **C6** Hardware: ATOM Lite (ESP32-PICO-D4, 4 MB flash, no PSRAM, Wi-Fi only, one button, one RGB LED).

## Functional requirements

### Phase 1 — Monitoring

| ID | Requirement |
|----|-------------|
| F1.1 | Show for each unit: outdoor, supply, extract, exhaust and indoor temperatures |
| F1.2 | Show the requested power, mode, temperature and zone, and their control source (manual, schedule, temporary) |
| F1.3 | Show the current season (heating or non-heating) |
| F1.4 | Show requested and actual airflow where the unit measures it |
| F1.5 | Show active alarms and warnings, including clogged filter and filter-change interval |
| F1.6 | Show the connection health of each unit (online, offline, last successful poll) |
| F1.7 | Update the UI live, within about 30 s of a change on the unit (bounded by the 5 s batch-spacing rule, see [04](04-modbus-interface.md#poll-groups)) |

### Phase 2 — Control

| ID | Requirement |
|----|-------------|
| F2.1 | Set the ventilation power of each unit, within the range its fan-control method allows |
| F2.2 | Set the operating mode of each unit, offering only the modes its configuration allows |
| F2.3 | Confirm every write by reading the value back, and show success or failure |
| F2.4 | Keep an audit log of who changed what and when |
| F2.5 | Reset the filter-change interval after a filter replacement |
| F2.6 | Acknowledge resettable alarms |

### Phase 3 — Scheduling

| ID | Requirement |
|----|-------------|
| F3.1 | Separate weekly programmes for the heating season and the non-heating season |
| F3.2 | A configuration setting selects the schedule behaviour: **Mode A**, where the ESP32 runs the schedule, or **Mode B**, where the units run their own schedule ([ADR-0005](adr/0005-dual-schedule-modes.md)) |
| F3.3 | Temporary override ("boost for 30 min") that returns to the schedule afterwards |
| F3.4 | Season selection: from the unit's own season, manual, or by date |

### Cross-cutting

| ID | Requirement |
|----|-------------|
| F4.1 | Sign in with a username and password. Roles: `admin` (control and configuration) and `viewer` (read-only) |
| F4.2 | First-time setup (Wi-Fi, admin account, unit IP addresses) without reflashing |
| F4.3 | Firmware update over the air from the web UI |
| F4.4 | Export and import the configuration (excluding secrets) |

## Non-functional requirements

| ID | Requirement |
|----|-------------|
| N1 | **Safety of the units**: never write RD5 service parameters, and only write the documented "normal control" registers |
| N2 | **Protocol etiquette**: keep at least 5 s between multi-register batches to the same unit (Atrea RD5 rule) |
| N3 | **Write economy**: write only on change, and cap writes per unit per day (values persist on the unit) |
| N4 | **Resilience**: recover on its own from Wi-Fi loss, unit reboots and ESP32 resets. Watchdog enabled |
| N5 | **Security**: see [07-security.md](07-security.md). Authenticated control, encrypted transport, signed updates |
| N6 | **Resource budget**: run in about 520 KB SRAM without PSRAM. Firmware and web assets fit in one 1.5 MB OTA slot |
| N7 | **Testability**: protocol, decoding and scheduling logic unit-tested on the host. A simulated RD5 unit is used in CI |
| N8 | **Documentation**: every decision in an ADR, and docs kept in step with code |

## Out of scope (for now)

- Native iOS/Android app. The PWA comes first, see [ADR-0004](adr/0004-pwa-served-from-device.md).
- Long-term history storage and charts beyond a small in-memory buffer.
- Integration with other home-automation systems.
- Changing RD5 service or commissioning parameters.
