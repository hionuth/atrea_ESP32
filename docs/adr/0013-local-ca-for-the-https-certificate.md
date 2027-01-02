# ADR-0013: A local CA on the owner's computer for the HTTPS certificate

- **Status:** Accepted
- **Date:** 2027-01-02

## Context

The controller serves HTTPS with a certificate it generated itself (ADR-0008). Browsers warn about
it on every new device, the warning trains people to click through, and the app's service worker
needs a trusted certificate. Public CAs can't issue certificates for `atrea.local` or private IP
addresses. Over Tailscale the phone reaches the controller by IP address, since mDNS names don't
cross the tunnel.

## Decision

- **`tools/local-ca`** (Python, `cryptography`) creates a small CA on the owner's computer, in
  `~/.atrea/ca` (private key readable only by the owner). Its certificate is installed once on
  each phone and computer that uses the app. The CA key is ECDSA P-384 (signatures SHA-384): only
  phones and browsers check it. The controller's own key stays P-256.
- **Name constraints** (critical) limit the CA to `atrea.local` and private addresses
  (10/8, 172.16/12, 192.168/16, and 100.64/10 for Tailscale). Even if the CA key leaked, it
  couldn't be used to impersonate any other site to the devices that trust it. Path length 0: it
  can't create sub-CAs.
- **The controller's private key never leaves it.** `local_ca.py enroll` signs in as an admin,
  asks for a certificate request (`GET /api/tls/csr`, CN and DNS name `atrea.local` plus the
  controller's current IPv4 address), signs it, and uploads the certificate
  (`PUT /api/tls/certificate`). The controller accepts it only if it is for its own key, names
  `atrea.local`, isn't a CA certificate and allows TLS server use; then it restarts to serve it.
- **Enrollment is bound to the key being served:** the tool pins the certificate the controller
  presents on the first connection and refuses a request whose public key differs from it. On the
  first enrollment the owner confirms the fingerprint, ideally against the one the controller logs
  over USB at boot (`--expect-fingerprint`). Later enrollments are verified against the CA.
- **Validity 825 days** (Apple platforms refuse longer TLS certificates). Re-enrolling renews it.
- **Going back:** `DELETE /api/tls/certificate` (Settings → Certificate) makes a new self-signed
  certificate for the same key. A factory reset also returns to a new key and self-signed
  certificate.

## Alternatives considered

- **Keep self-signed and accept the warning:** works, but warnings on every device and no service
  worker.
- **Generate the key on the computer and upload key and certificate:** simpler, but the private key
  would cross the network and exist in two places.
- **Tailscale Serve with a `*.ts.net` certificate in front of the controller:** needs an always-on
  proxy host and only helps remote access; the home network still sees the self-signed one.
- **A CA without name constraints:** a leaked key could then impersonate any site to the owner's
  phone.

## Consequences

- One-time steps per device: install the CA certificate (iOS also needs "full trust" enabled).
  Described in `docs/user-guide.md`.
- If the controller's IP address changes, the IP in the certificate no longer matches; `atrea.local`
  still works, and re-enrolling fixes the IP. A DHCP reservation in the router avoids it.
- The CA key is a second secret to back up, next to the firmware signing key (ADR-0012).
- Tested on the ATOM Lite: enrollment pinned by the USB-logged fingerprint, certificate installed,
  and connections verify against the CA by name and by IP, while the system trust store (without
  the CA) still refuses them.
