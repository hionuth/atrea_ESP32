# ADR-0009: Apache-2.0 license and a public repository

- **Status:** Accepted
- **Date:** 2027-01-01

## Context

The owner decided the repository stays **public** and left the choice between MIT and
Apache-2.0 to the design.

## Decision

- License the project under the **Apache License 2.0**.
- Keep the GitHub repository public.

## Alternatives considered

- **MIT:** shorter and equally permissive, but it has no explicit patent grant and no
  NOTICE/attribution mechanism.
- Apache-2.0 fits better because:
  - it includes an explicit patent licence and patent-retaliation clause;
  - it matches the licence of the main community references (`mstefany/atrea-modbus`, `ha-atrea`),
    which keeps attribution simple if ideas or snippets are reused with credit;
  - it's compatible with the ESP-IDF licence (Apache-2.0).

## Consequences

- A `LICENSE` file (the official Apache 2.0 text) sits at the repo root. Source files get an
  SPDX header: `// SPDX-License-Identifier: Apache-2.0`.
- Third-party code reused under Apache-2.0 keeps its notices. A `NOTICE` file is added if required.
- Public visibility enables free CodeQL, secret scanning with push protection, dependency review
  and Scorecard ([ADR-0007](0007-github-actions-ci.md)).
- Public visibility also means **no house-specific data** in the repo: no Wi-Fi credentials, unit
  passwords, LAN IP addresses or probe captures with identifying data. Probe results are
  committed with IPs and serial numbers redacted.
