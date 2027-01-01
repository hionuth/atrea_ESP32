# ADR-0003: Own Modbus TCP client in a portable core

- **Status:** Accepted
- **Date:** 2027-01-01

## Context

We need a Modbus TCP *client* for two RD5 units. RD5 needs ≥ 5 s between multi-register
batches, probably allows only one connection, and every response must be validated strictly.
We want to test this logic on the host and in CI against a simulator.

## Decision

Implement a small Modbus TCP client ourselves:

- `core/modbus`: pure encode/decode of MBAP and PDUs for FC01, 02, 03, 04, 05, 06 and 16, plus
  exception responses. No I/O, no allocation, fixed 260-byte buffers.
- `platform/net`: a thin socket transport (lwIP BSD sockets) with timeouts.
- `core/rd5` and the poll planner sit on top and own the timing rules.

## Alternatives considered

- **Espressif `esp-modbus` component** (TCP master supported): mature, but its master API is
  built around a parameter-descriptor table and internal timing. That makes the RD5 spacing rule,
  per-unit connections and host testing harder to control, and it adds code we wouldn't use.
- **libmodbus:** LGPL, assumes a POSIX environment, larger than needed.

## Consequences

- We own and test about 500 lines of protocol code, fuzzed in CI (Modbus response parser).
- The same core compiles for the host, so the integration tests against `tools/rd5-sim`
  exercise the real client code.
