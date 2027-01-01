# ADR-0010: NVS encryption comes with flash encryption (hardening level L2)

- **Status:** Accepted
- **Date:** 2027-01-01
- **Amends:** [ADR-0008](0008-local-auth-and-https.md) ("stored ... in encrypted NVS")

## Context

ADR-0008 and the first security design assumed NVS could be encrypted from the start. ESP-IDF
offers two NVS encryption schemes: one based on the **HMAC peripheral**, and one based on **flash
encryption**. The ATOM Lite uses the original ESP32, which has no HMAC peripheral. On this chip,
NVS encryption is only available together with flash encryption, which burns eFuses permanently.

## Decision

- Until the hardening decision in M3, NVS is stored **unencrypted** (hardening level L1).
- NVS encryption is enabled **together with flash encryption and Secure Boot V2** if level L2 is
  chosen in M3 (this depends on the chip revision, open question Q6).
- All other protections stay: salted PBKDF2 password hashes, no secrets in logs, factory reset by
  physical button, and no secrets in the public repository.

## Alternatives considered

- **Enable flash encryption now (development mode):** reversible only a limited number of times,
  complicates USB development, and the chip revision isn't known yet.
- **Application-level encryption with a key in flash:** the key would sit next to the data, so
  it adds complexity without real protection against someone holding the device.

## Consequences

- At L1, someone with physical access to the device can read the Wi-Fi password and the
  TLS private key. Accepted for a device inside the house.
- [07-security.md](../07-security.md#firmware-integrity) and
  [03-firmware-design.md](../03-firmware-design.md#storage-nvs) describe this.
