# Device bring-up log

First run of the firmware on the ATOM Lite, against `tools/rd5-sim` on the Mac (the real units
still had Modbus TCP disabled). House-specific addresses are left out (public repository).

## 2027-01-01 — firmware 0.0.1 (M2 platform layer)

| Item | Result |
|------|--------|
| Chip | ESP32-PICO-D4, **revision v1.1**, 4 MB embedded flash, 40 MHz crystal (esptool reports 41.01 MHz measured; harmless) |
| Flashing | `esptool` 5.7 at 115200 baud from a venv, images built in the ESP-IDF 5.5.7 container. 921600 baud failed |
| Original firmware | Full 4 MB backup taken before the first flash (kept outside the repository) |
| Wi-Fi | Joined the 2.4 GHz network in about 2.5 s, WPA2-PSK/CCMP, RSSI -61 to -70 dBm |
| Time | SNTP synced in 2.6–33 s, EET time zone applied |
| Polling | Both units online about 8.7 s after boot, one connection each, **0 spacing violations** with the simulator in strict-timing mode at 200 ms |
| Readings | Ventilation, power 35, source schedule; ODA ~5.8 °C, SUP ~20 °C, IDA 21.0–21.5 °C; no alarms |
| Memory | Free heap about 203 KB, minimum about 198 KB after boot |
| LED | Blue (setup) before Wi-Fi, then green with both units online |

## Findings

1. **Half-open connection after a reset (Q16, R11).** `esptool`'s reset and the serial port's
   auto-reset both reboot the device mid-connection. The server (simulator, and probably the
   RD5) keeps the dead connection and refuses the new one, because one client is allowed. The
   firmware kept retrying with backoff and **recovered by itself** when the simulator's 5-minute
   idle timeout freed the slot. How the real RD5 behaves is to be measured in M1.
2. **Offline reason not reported before first contact.** The status log showed
   "offline (ok)" because failures before the first success didn't change the published state.
   Fixed: a new failure reason now counts as a change. There's a unit test for it. Boot now logs
   "connecting" until the first attempt.
3. **Transport timeouts use `CLOCK_MONOTONIC` directly**, so an SNTP time jump can't affect
   them (hardening, no failure observed).
4. **Docker build through the macOS shared folder truncated an object file.** Builds now use a
   container-local build directory (see the development guide).
