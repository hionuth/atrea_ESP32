# ADR-0002: Custom firmware on ESP-IDF (C++17)

- **Status:** Accepted
- **Date:** 2027-01-01

## Context

The owner wants full control and flexibility over the firmware. The device handles credentials,
serves HTTPS and writes to ventilation units, so security features (signed OTA, NVS encryption,
secure boot, flash encryption), memory behaviour without PSRAM, and testability matter more than
speed of first prototype.

## Decision

Write our own firmware on **Espressif ESP-IDF v5.x** in **C++17**, built with `idf.py`/CMake.
Domain logic lives in a portable core component with no ESP-IDF dependencies, so it is
host-testable.

## Alternatives considered

- **ESPHome:** fast, but YAML-driven and built around Home Assistant. Custom auth, scheduling
  and a write-safety layer would fight the framework. Its Modbus support is aimed at RTU.
- **Arduino core (PlatformIO):** quicker start and big library ecosystem, but weaker access to
  ESP-IDF security features and task control, and libraries of mixed quality.
- **MicroPython:** easy, but heavy on RAM, with weaker TLS performance and no secure boot story.

## Consequences

- More code to write (HTTP routing, provisioning), offset by ESP-IDF components (`esp_https_server`,
  `esp_https_ota`, NVS, SNTP, mDNS).
- First-class access to Secure Boot V2, flash encryption and app rollback.
- CI uses the official `espressif/idf` container, pinned by digest.
