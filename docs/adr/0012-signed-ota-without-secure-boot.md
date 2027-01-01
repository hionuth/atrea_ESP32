# ADR-0012: Signed over-the-air updates without secure boot

- **Status:** Accepted
- **Date:** 2027-01-02

## Context

Once the controller sits next to the ventilation units, updates must not need a USB cable. An
update path is also an attack path: whoever can install firmware controls the device and, from
M4 on, the units. The ATOM Lite's ESP32 is revision v1.1, so Secure Boot V2 isn't available
(docs/07-security.md), and the L2 hardening decision is still open.

## Decision

- **Updates are uploaded from the web app** (admin only, CSRF header) to `POST /api/ota` and
  streamed into the spare app slot.
- **The image must be signed** with the owner's ECDSA P-256 key (ESP-IDF's ECDSA "V1" app
  signing scheme, the one the ESP32 v1.1 supports: `CONFIG_SECURE_SIGNED_APPS_NO_SECURE_BOOT`
  with `CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT`). ESP-IDF verifies the signature against
  the public key built into the *running* firmware when the upload completes, before the boot
  partition is switched.
- **Before anything is written**, the header is checked: ESP32 app image, this project, fits the
  slot, and not older than the running version unless the admin ticks "allow an older version".
- **The bootloader does not verify signatures.** Without secure boot, anyone who can flash over
  USB can replace the bootloader as well, so a boot-time check adds no protection; it would only
  force every development flash to be signed.
- **Rollback:** a new image is on probation. It marks itself valid after being healthy (home
  Wi-Fi and web server up) for 60 s in a row. If it crashes first, or isn't valid 5 minutes after
  boot, the bootloader returns to the previous image (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`).
- **Keys:** the private key lives outside the repository (`~/.atrea/ota-signing-key.pem`,
  created by `tools/signing/new-key.sh`, backed up by the owner). The build takes the public key
  from `firmware/keys/verification_key.bin` (git-ignored). CI builds with a throwaway key whose
  private half is deleted at once, so CI images accept no updates. Release images are built and
  signed locally (`tools/signing/sign.sh`).

## Alternatives considered

- **Unsigned updates behind the admin password:** a stolen or guessed admin session would be
  enough to install any firmware. Rejected.
- **Secure Boot V1 now:** burns eFuses permanently and belongs to the L2 decision.
- **Signing in CI with a key in GitHub secrets:** a compromised workflow or dependency could
  sign malicious firmware. Rejected (docs/07-security.md: keys are not stored in GitHub).
- **Pull updates from GitHub releases:** needs outbound internet access and trust in the release
  pipeline; a local upload keeps the device on the LAN only.

## Consequences

- A lost private key means the next update needs USB (at L1). A new key is introduced by an
  update signed with the old key that carries the new public key.
- The public key is part of the firmware image, so it changes only with an update.
- An admin can still install an *older signed* image on purpose ("allow an older version").
  Anti-rollback through eFuses is part of L2.
- Any restart ends all sessions (they are kept in RAM), so the app asks to sign in again after
  an update.
- Tested on the ATOM Lite: unsigned and wrong-key images are refused by the signature check, an
  older image is refused before writing, a signed image installs in about 15 s and keeps itself
  after the self-test, and an image that fails its self-test rolls back after 5 minutes.
