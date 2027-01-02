# Documentation index

| # | Document | Purpose |
|---|----------|---------|
| 01 | [Requirements](01-requirements.md) | What the system must do, functional and non-functional |
| 02 | [Architecture overview](02-architecture-overview.md) | Context, building blocks, data flows, deployment |
| 03 | [Firmware design](03-firmware-design.md) | Tasks, modules, state model, storage, OTA |
| 04 | [Modbus interface](04-modbus-interface.md) | RD5 register map, poll groups, write procedures |
| 05 | [Scheduling](05-scheduling.md) | Schedule modes A and B, season profiles, failure behaviour |
| 06 | [Web API and UI](06-web-api-and-ui.md) | REST/WebSocket API and the PWA |
| 07 | [Security](07-security.md) | Threat model, authentication, TLS, OTA, hardening |
| 08 | [CI and quality](08-ci-and-quality.md) | GitHub Actions pipeline, SAST, dependency and secret scanning |
| 09 | [Delivery plan](09-delivery-plan.md) | Milestones, acceptance criteria, sequencing |
| 10 | [Open questions and risks](10-open-questions.md) | Things to verify on the real units, risks |
| — | [User guide](user-guide.md) | Setup, everyday use, trusted certificate, Tailscale, updates, troubleshooting |
| — | [Development guide](development.md) | Local build, test and security-check commands |
| — | [API reference](api/openapi.yaml) | OpenAPI description of the REST API |
| — | [ADRs](adr/README.md) | Record of architectural decisions |
| — | [Research sources](research/sources.md) | Where the register map and behaviour come from |
| — | [Web UI observations](research/web-ui-observations.md) | Reference values from the units' own UI, for cross-checking |
| — | [Vulnerability triage](security/triage.md) | Known CVEs in shipped dependencies and why they don't apply |
| — | [Device bring-up log](research/device-bringup.md) | Results and findings from running the firmware on the ATOM Lite |

## Conventions

- Diagrams use [Mermaid](https://mermaid.js.org/) so GitHub renders them inline.
- Register notation follows Atrea: `C` coil, `D` discrete input, `I` input register,
  `H` holding register, then the index number, for example `H10708`.
- A decision is recorded in an ADR before it is implemented. Docs are updated in the same
  pull request as the code that changes the behaviour they describe.
