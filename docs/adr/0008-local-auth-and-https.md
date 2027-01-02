# ADR-0008: Local users, password auth and HTTPS on the device

- **Status:** Accepted
- **Date:** 2027-01-01

## Context

The owner asked for a username and password. The device is reachable from every device on the
home Wi-Fi and from the tailnet, and from phase 2 on it can change the ventilation.

## Decision

- Local user accounts on the device, with roles `admin` and `viewer`.
- Passwords stored as PBKDF2-HMAC-SHA256 with a per-user salt, in encrypted NVS. Lockout and backoff on failures.
- Cookie-based sessions (`HttpOnly; Secure; SameSite=Strict`) plus a custom-header CSRF check.
- **HTTPS only** (TLS 1.2/1.3, ECDSA P-256). The certificate is generated on the device or
  signed by a local CA the owner installs on the phone ([ADR-0013](0013-local-ca-for-the-https-certificate.md)).

Details are in [07-security.md](../07-security.md).

## Alternatives considered

- **No auth on the LAN, rely on Tailscale:** anyone on Wi-Fi (guests, compromised IoT) could change settings.
- **HTTP Basic auth over plain HTTP:** the password is sent in clear on Wi-Fi.
- **Rely on Tailscale identity only (Tailscale Serve headers):** doesn't cover access on home Wi-Fi without Tailscale.

## Consequences

- TLS costs about 40 KB RAM per session, so sessions are capped at 2.
- The phone has to trust the certificate once, for a clean experience and PWA service-worker support.
- Forgotten admin password means a factory reset through the physical button.
