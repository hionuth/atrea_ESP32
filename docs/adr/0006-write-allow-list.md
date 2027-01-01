# ADR-0006: Write allow-list and unit-safety policy

- **Status:** Accepted
- **Date:** 2027-01-01

## Context

Modbus gives write access to many RD5 registers, including commissioning and service parameters
that Atrea says "must not be changed". Written values persist on the unit, and no write-endurance
limit is documented. A bug in the firmware or UI must not be able to damage the units'
configuration or wear their memory.

## Decision

All writes go through one `WritePolicy` component that enforces:

1. **Allow-list:** `H10700–H10703`, `H10708–H10711`, `C10005`, `C10007`. Nothing else, ever. Extending
   it needs a new ADR.
2. **Range and availability checks** derived from the unit's configuration (`H10510`, `C10508`,
   `C10509`, `H11700`, `I11401`).
3. **No-op suppression:** no write if the value in effect already matches.
4. **Rate limits:** one write per register per 10 s, and a configurable daily budget per unit (default 500).
5. **Read-back confirmation** before success is reported.

Releases before phase 2 (v0.x, v1.0) contain **no write path at all**, checked by a simulator test.

## Alternatives considered

- Validation only in the UI or API layer: the scheduler and future code paths could bypass it.
- Deny-list of dangerous registers: fails open for anything forgotten.

## Consequences

- New features that need other registers (e.g. season setting `H11401`, BMS temperatures) need an ADR.
- Property-based tests cover the policy. Semgrep has a project rule flagging any Modbus write call
  outside `WritePolicy`.
