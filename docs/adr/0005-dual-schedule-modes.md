# ADR-0005: Selectable schedule ownership — Mode A (ESP32) / Mode B (unit)

- **Status:** Accepted
- **Date:** 2027-01-01

## Context

The owner wants a configuration setting to choose between:

- **A:** the ESP32 runs the heating and non-heating season schedules.
- **B:** the ESP32 configures the schedule, and the units run it.

Research findings:

- The RD5 **Modbus map has no registers for the weekly programme**. Only the control source
  (Manual / Schedule / Temporary, `H10700–H10703`) and the values in effect are accessible.
- The RD5 **HTTP interface** used by open-source projects also only switches Manual / Weekly /
  Temporary. No project reads or writes the programme intervals. The interface is undocumented,
  plain HTTP, and reportedly deprecated by Atrea.

## Decision

Provide the `schedule.mode` setting with:

- **Mode A — ESP32 runs the schedule.** The units' parameters are set to Manual, and the ESP32
  applies switch points from weekly programmes for each season (details in
  [05-scheduling.md](../05-scheduling.md)).
- **Mode B — units run their own schedule.**
  - **B1 (delivered):** the ESP32 shows the programme state, does temporary overrides and
    "resume schedule". The programme is edited in the Atrea web UI or CP-Touch.
  - **B2 (conditional):** the ESP32 edits the units' programmes, **only if** spike S2 shows this
    can be done reliably through the RD5 web interface. Go/no-go recorded in a follow-up ADR.

Default after phase 3 install: Mode B (no change to how the units behave today).

## Alternatives considered

- **Mode A only:** simplest, but loses the units' own resilience when the ESP32 is down.
- **Promise B2 without research:** would rely on undocumented behaviour. Not acceptable for writes to the units.

## Consequences

- Switching modes changes the control-source registers, so it needs an explicit confirmation.
- Mode A depends on correct time (SNTP). Without it, no schedule writes happen.
- B2 may never ship. If so, the units' programmes are still edited in the Atrea UI, and the ESP32
  UI links there.

## Status (2027-01-02)

Mode A (M6) and Mode B1 (M5) are implemented; Mode B is the default. Switching to Mode A needs
"Allow control" and asks for confirmation; leaving it hands control back to the units' programmes.
