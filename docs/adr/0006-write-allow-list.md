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

Releases before phase 2 (v0.x, v1.0) contained **no write path at all**, checked in CI.

## Implementation (M4)

- `firmware/components/core/src/policy/`: `write_policy` (the checks above) and `control_job`,
  the only code that calls Modbus write functions (Semgrep rule
  `atrea-modbus-write-outside-write-policy`). The API checks a request against the latest state
  first; the job checks again, with fresh values and the budget, before each write.
- **Control is off by default.** An admin enables it in Settings ("Allow control"); a new or reset
  controller, and an imported configuration, never switch it on. CI checks the default.
- A request that hits the rate limit waits for the register (within the job's 90 s deadline)
  instead of being refused, so "change, then hand back to the schedule" works in one go.
- Only power (`H10708`), mode (`H10709`) and the power and mode control sources (`H10700`,
  `H10701`) are offered; temperature and zone (`H10710`, `H10711`, `H10702`, `H10703`) stay on the
  allow-list for later features but no request can reach them yet.
- Tested: a randomized test sends thousands of request sequences in random states and asserts
  every write is on the allow-list, in range, and rate-limited; an end-to-end test runs jobs
  against `rd5-sim` with strict timing.

## Alternatives considered

- Validation only in the UI or API layer: the scheduler and future code paths could bypass it.
- Deny-list of dangerous registers: fails open for anything forgotten.

## Consequences

- New features that need other registers (e.g. season setting `H11401`, BMS temperatures) need an ADR.
- Property-based tests cover the policy. Semgrep has a project rule flagging any Modbus write call
  outside `WritePolicy`.
