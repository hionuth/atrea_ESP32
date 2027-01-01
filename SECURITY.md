# Security policy

## Reporting a vulnerability

Please **don't open a public issue** for security problems. Report them privately through
GitHub's [private vulnerability reporting](https://github.com/hionuth/atrea_ESP32/security/advisories/new)
for this repository.

Include what you found, how to reproduce it, and the firmware version (`/api/health`, once available).
You should get a first response within 7 days.

## Scope

- The ESP32 firmware, its web API and UI, and the tools in `tools/`.
- Not in scope: the Atrea units themselves or the Modbus TCP protocol, which has no authentication by
  design. See [docs/07-security.md](docs/07-security.md#residual-risk-modbus-itself) for the
  recommended network measures.

## Supported versions

Only the latest release gets security fixes.

## How the project handles security

See [docs/07-security.md](docs/07-security.md) (threat model and design) and
[docs/08-ci-and-quality.md](docs/08-ci-and-quality.md) (automated checks on every change).
