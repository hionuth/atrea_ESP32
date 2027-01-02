# Atrea ESP32 Controller

Custom firmware for an **M5Stack ATOM Lite (ESP32)** that monitors and controls two
**Atrea DUPLEX** heat-recovery ventilation units with **RD5** control:

- DUPLEX 280 ECV5.RD5
- DUPLEX 380 ECV5.RD5

The ESP32 talks to both units over **Modbus TCP** on the home LAN. It serves a mobile-friendly
web app (PWA) that you use from a phone on home Wi-Fi, or from anywhere through the existing
Tailscale setup.

> Status: **design phase.** No firmware has been written yet. See the
> [delivery plan](docs/09-delivery-plan.md).

## Scope by phase

| Phase | Capability |
|-------|------------|
| 1 | Monitoring: temperatures, mode, power, airflow, season, alarms, filter warnings |
| 2 | Control: ventilation power (and mode) for each unit |
| 3 | Scheduling: weekly programmes for heating and non-heating seasons, with a setting for who runs them (Mode A: ESP32, Mode B1: the units) |

## Documentation

**Using the controller:** see the [user guide](docs/user-guide.md) (setup, the app, a trusted
certificate, remote access with Tailscale, updates, troubleshooting).

All design documentation lives in [`docs/`](docs/README.md):

- [Requirements](docs/01-requirements.md)
- [Architecture overview](docs/02-architecture-overview.md)
- [Firmware design](docs/03-firmware-design.md)
- [Modbus interface and register map](docs/04-modbus-interface.md)
- [Scheduling](docs/05-scheduling.md)
- [Web API and UI](docs/06-web-api-and-ui.md)
- [Security and threat model](docs/07-security.md)
- [CI, quality and security checks](docs/08-ci-and-quality.md)
- [Delivery plan](docs/09-delivery-plan.md)
- [Open questions and risks](docs/10-open-questions.md)
- [Architecture Decision Records](docs/adr/README.md)
- [Research sources](docs/research/sources.md)

## License

Licensed under the [Apache License 2.0](LICENSE). See [ADR-0009](docs/adr/0009-license-and-visibility.md).
