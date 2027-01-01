# 07 — Security and threat model

## Assets

| Asset | Why it matters |
|-------|----------------|
| Control of the ventilation units | Wrong settings affect comfort, humidity, frost protection and energy use |
| User credentials and sessions | Give control of the units |
| Home Wi-Fi passphrase (stored on the device) | Gives access to the whole LAN |
| Firmware integrity | A malicious image could do anything the device can |
| Unit configuration (service parameters) | Could put a unit into a bad or unsafe state. Never written by us |

## Trust boundaries and adversaries

```mermaid
flowchart LR
    subgraph internet[Internet — untrusted]
        attacker1([Remote attacker])
    end
    subgraph tailnet[Tailnet — trusted devices]
        phoneR([Phone away from home])
    end
    subgraph lan[Home LAN / Wi-Fi]
        phone([Phone at home])
        iot([Other LAN devices<br/>incl. compromised IoT, guests])
        esp[ESP32 controller]
        units[RD5 units :502 / :80]
    end
    attacker1 -. no inbound path .-x esp
    phoneR -- Tailscale --> esp
    phone -- HTTPS --> esp
    iot -- "could reach" --> esp
    iot -- "could reach<br/>(Modbus has no auth!)" --> units
    esp -- Modbus TCP --> units
```

| Adversary | Capability | Main mitigations |
|-----------|-----------|------------------|
| Internet attacker | No inbound path (no port forwarding, no cloud) | Don't expose the device. Tailscale for remote access |
| LAN device or Wi-Fi guest | Can reach the ESP32 web port, and **the units' Modbus port directly** | ESP32: authentication, TLS, lockout. Units: **network segmentation (below)** |
| Tailnet member | Reaches the ESP32 through the subnet route | Tailscale ACLs limit who can reach the ESP32 IP. ESP32 authentication still applies |
| Physical access | Can reflash over USB, or read flash | Flash encryption and Secure Boot at hardening level L2. Factory reset wipes secrets |
| Supply chain | Malicious dependency or CI compromise | Pinned dependencies and actions, dependency scanning, signing key kept out of CI |

### Residual risk: Modbus itself

Modbus TCP has **no authentication or encryption**. Any device on the LAN can read and write
the units directly, whatever the ESP32 does. The ESP32 doesn't make that worse, but it can't fix
it. Recommended network measures (documented, not enforced by us):

1. Put both units and the ESP32 on a separate VLAN or SSID if the router supports it, **or**
2. Use a router firewall rule so only the ESP32's IP may reach TCP 502 (and the units' web
   port 80) on the two unit IPs.
3. Leave Modbus TCP enabled only on the units we use (both).
4. Keep the RD5 web interface password changed from the default.

## Authentication and authorisation

| Item | Design |
|------|--------|
| Accounts | Local users stored on the device. Roles `admin` and `viewer`. At least one admin |
| Password storage | PBKDF2-HMAC-SHA256 (mbedTLS HMAC, hardware-accelerated SHA), per-user 16-byte random salt, 4,000 iterations by default (`CONFIG_ATREA_PBKDF2_ITERATIONS`). Measured on the ATOM Lite: 20,000 took 3.1 s, so 4,000 take about 0.6 s per sign-in. Each stored hash keeps its own iteration count. Stored in NVS (encrypted from L2, [ADR-0010](adr/0010-nvs-encryption-with-flash-encryption.md)). Unknown usernames are checked against a dummy hash of the same cost, so timing doesn't reveal which accounts exist |
| First account | Created in **setup mode**: the open setup network plus a **button press within 60 s** to confirm ([ADR-0011](adr/0011-setup-access-point-with-button-confirmation.md)). Development builds can still create it from `CONFIG_ATREA_ADMIN_PASSWORD` in the git-ignored `sdkconfig.local`. The plaintext then stays in that build's image, so that path is for development only |
| Password policy | At least 12 characters, checked against an embedded list of common passwords, not equal to the username |
| Brute-force protection | After 5 failures per source IP, exponential backoff (up to 15 min). Also a global limit of 20 failures in 10 min. Lockouts go into the audit log |
| Sessions | 256-bit random token from the hardware RNG, kept only in RAM (hashed). Cookie `HttpOnly; Secure; SameSite=Strict`. Idle 12 h, absolute 7 days. All cleared on password change or reboot |
| CSRF | `SameSite=Strict`, plus a required custom header on state-changing requests. No CORS: cross-origin requests are rejected |
| Authorisation | Every handler declares its minimum role. Default is deny |
| Recovery | Forgotten admin password means a factory reset through the button (physical presence). Factory reset erases the configuration, accounts and TLS identity, then the device starts in setup mode |

## Transport security

- TLS 1.2 and 1.3 only (mbedTLS). ECDHE key exchange. AES-GCM or ChaCha20-Poly1305. ECDSA P-256
  certificate.
- **Trust on the phone:** the device certificate is self-signed, so browsers warn until it is
  trusted. Options, documented in the user guide:
  1. **Local CA (recommended):** `tools/local-ca` creates a small CA on your laptop, the CA cert
     is installed once on the phone (iOS: install the profile and enable full trust; Android:
     user CA), and the device cert is signed by it. This gives a clean padlock and allows the
     PWA service worker.
  2. Accept the self-signed certificate in the browser (works, with warnings and no service
     worker).
  3. **Tailscale Serve** on the subnet-router host as an HTTPS front end with a real `*.ts.net`
     certificate, proxying to the ESP32. To check if that proxy target is supported in your
     setup **(verify)**.
- HTTP port 80 only redirects. HSTS is sent once the certificate is trusted (config flag).
- Response security headers: `Content-Security-Policy: default-src 'self'; frame-ancestors 'none'`,
  `X-Content-Type-Options: nosniff`, `Referrer-Policy: no-referrer`, `Cache-Control: no-store`
  for API responses.

## Firmware integrity

| Level | Measures | Reversible? |
|-------|----------|-------------|
| **L1 — development / default** | Signed application images, verified when an update is installed (`CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT`, ECDSA scheme; not at boot, see [ADR-0012](adr/0012-signed-ota-without-secure-boot.md)), app rollback after a failed self-test. NVS is **not** encrypted at this level (see note) | Yes |
| **L2 — hardened** | L1 + **Secure Boot V2** + **flash encryption (release mode)** + **NVS encryption** + JTAG and ROM download disabled by eFuse, optional anti-rollback | **No (eFuses are permanent)** |

> **NVS encryption on the ESP32 (classic).** The ATOM Lite's ESP32 has no HMAC peripheral, so
> ESP-IDF's HMAC-based NVS encryption isn't available. The only scheme is the one based on flash
> encryption. So encrypting the stored Wi-Fi password, user hashes and TLS key is tied to the L2
> decision (M3). Until then, anyone with physical access to the device can read them. That's an
> accepted L1 risk: password hashes are still salted PBKDF2, and the Wi-Fi password is what the
> house already shares with its devices.

- Secure Boot V2 needs ESP32 silicon revision v3.0 or later. **This ATOM Lite is revision v1.1**
  (read on 2027-01-01), so L2 on this unit could only use the older Secure Boot V1. The M3
  decision has to weigh: Secure Boot V1 plus flash encryption, L1 only, or a newer board.
- **Signing keys are not stored in GitHub.** CI builds with a throwaway key, so its images accept
  no updates. Release images are signed locally (`tools/signing/sign.sh`) with a key kept outside
  the repository and backed up offline. A lost key means USB reflashing at L1, or no more updates
  at L2.
- OTA accepts only images that pass the signature check, match the project name, and have a
  version ≥ current (unless the admin ticks "allow an older version"). The header is checked
  before anything is written; the signature when the upload completes.

## Secure coding rules

- Core logic in portable C++ with no dynamic allocation in hot paths. Bounded buffers for
  every Modbus frame (max 260 bytes ADU) and HTTP body.
- Every Modbus response is validated: length, transaction ID, unit ID, function code,
  exception code, byte count.
- Every API input is validated against a schema before it reaches the domain layer.
- The write allow-list is enforced in one place ([ADR-0006](adr/0006-write-allow-list.md)).
- No secrets in logs: passwords, session tokens, Wi-Fi passphrase and private keys are redacted
  at the logging layer.
- Compiler hardening: `-fstack-protector-strong`, `-D_FORTIFY_SOURCE=2` where the toolchain
  supports it, `-Wall -Wextra -Werror` on project code. ESP-IDF stack-smashing protection and
  heap poisoning on in debug builds.
- Host tests run with AddressSanitizer and UndefinedBehaviorSanitizer. A fuzz target covers the
  Modbus response parser and the JSON request parser (libFuzzer, nightly in CI).

## Security checks in CI

See [08-ci-and-quality.md](08-ci-and-quality.md): CodeQL, Semgrep, cppcheck, clang-tidy,
gitleaks, OSV-Scanner, `npm audit`, Dependabot, dependency review, zizmor (workflow security),
OpenSSF Scorecard, and SBOM generation.

## Security testing before each release

- [ ] Sign-in brute-force and lockout behaviour
- [ ] Session expiry and invalidation after password change
- [ ] CSRF: a cross-origin form post is rejected
- [ ] Viewer can't call admin endpoints (automated test of the full matrix)
- [ ] OTA rejects an unsigned image, a wrong-project image and a downgrade
- [ ] TLS configuration scan (e.g. `testssl.sh` against the device)
- [ ] No secrets in `/api/diag/logs` or the config export
