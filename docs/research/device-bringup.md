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

## 2027-01-01 — HTTPS server, sign-in and API (PR #6)

Tested from the Mac against the device (units still simulated), with a scripted end-to-end check of
20 cases: 401 without a session, wrong password, unknown user, CSRF header, correct sign-in, cookie
attributes, five security headers, `/api/me`, `/api/units`, `/api/health`, WebSocket with and
without a session, logout. **All 20 pass.**

| Item | Result |
|------|--------|
| TLS identity | ECDSA P-256 key and self-signed certificate generated on the device in **0.6 s**. Subject `CN=atrea.local`, SAN `DNS:atrea.local`. The logged SHA-256 fingerprint matches the one the browser/openssl sees |
| TLS handshake | about **0.9–1.0 s** per new connection (ESP32 rev v1.1, no ECC hardware) |
| Sign-in | about **1.6 s** in total (handshake plus PBKDF2 with 4,000 iterations). Wrong password 1.5 s and unknown user 1.6 s: no username timing leak |
| `/api/units` | 1.4 KB JSON, about 0.9 s including the handshake |
| Memory | free heap about 137 KB with the web server running, minimum 112–117 KB after the test |
| mDNS | `atrea.local` resolves from macOS (the first lookup after boot can be slow) |
| HTTP | port 80 answers 301 to `https://<device-ip>/` |

### Findings and fixes

1. **Main task stack overflow while generating the certificate.** mbedTLS key generation and
   signing need far more than ESP-IDF's 3.5 KB default, so the device boot-looped.
   `CONFIG_ESP_MAIN_TASK_STACK_SIZE=8192`.
2. **PBKDF2 cost.** 20,000 iterations took **3.1 s** on this chip, which would block the web
   server that long per sign-in. The default is now 4,000 (about 1.0 s measured at creation).
3. **Factory reset kept the accounts and TLS key.** It now erases the `atrea`, `auth` and `tls`
   namespaces, so a forgotten password can be recovered with the button.
4. **The WebSocket handler isn't called on the handshake in ESP-IDF 5.5** (no snapshot was sent,
   and unauthenticated clients weren't closed). Authentication moved to `ws_pre_handshake_cb`
   (unauthenticated clients are now refused *before* the upgrade). Registration moved to
   `ws_post_handshake_cb`, which queues the first snapshot.
5. **Logged certificate fingerprint was one byte short** (buffer size). Fixed.
6. **The Mac's DHCP address changed** (so the device couldn't reach the simulator). Reserve
   addresses for every machine the device talks to, as for the units.
7. Python's resolver on macOS doesn't resolve `atrea.local` reliably, while the system resolver
   does. Test scripts connect by IP and send `atrea.local` as TLS SNI and Host.

## 2027-01-01 — First-time setup (PR #8)

Done by the owner from an Android phone: erased NVS, setup-mode firmware (no Wi-Fi or admin
defaults), open network `Atrea-Setup-XXXX`, setup page at `https://192.168.4.1`, button
confirmation.

| Item | Result |
|------|--------|
| Setup mode | Started on a device without settings: open access point, setup page served, new certificate |
| Submission and button | The form was accepted and held. Pressing the button applied it and the device restarted onto the home Wi-Fi |
| After setup | Normal mode, sign-in with the new admin account, both (simulated) units online, free heap about 136 KB |

### Findings and fixes

1. **"202 Accepted" was sent as "500 Internal Server Error".** The ESP32 server's status-line
   mapping had no 202 and defaulted to 500, so the page showed an error instead of the countdown,
   even though the device was correctly waiting for the button (pressing it still worked). The
   mapping moved into the host-tested API, with `nullptr` for unknown statuses instead of a silent
   500. Every API test now checks that its response has a correct status line.
2. The Wi-Fi fallback (setup network after 3 minutes without Wi-Fi) has host tests but hasn't been
   tried on the device yet. To do at the next setup, for example when the units are switched to
   their real addresses.
