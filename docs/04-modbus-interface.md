# 04 — Modbus interface (Atrea RD5)

This document is the project's working copy of the RD5 register map. The primary source is
Atrea's *Modbus communication – RD5, aMotion* (EN, v04, 2025) and the *Index table for Modbus
TCP – RD5 control system* (2021). See [research/sources.md](research/sources.md). Where community
projects disagree with Atrea, Atrea wins. Anything not confirmed on our own units is marked
**(verify)** and tracked in [10-open-questions.md](10-open-questions.md).

> Only the **RD5** map applies. Atrea's newer **aMotion** controller uses a completely different
> map (`I1001…`, `H1001…`) and must not be mixed in.

## Connection

| Item | Value |
|------|-------|
| Transport | Modbus TCP, unit acts as server (slave) |
| Port | 502/TCP |
| Unit ID | Any value 1–255 (the unit ignores the ID but rejects 0). We use 1 |
| Enabling | Off from the factory. Service settings: **3. Settings / 3.15 Administration / 3.15.1 Modbus TCP = YES** (web UI or CP-Touch) |
| Concurrency | One client connection at a time (community observation) **(verify)** |
| Spacing | **≥ 5 s between multi-register read/write batches** (Atrea) |
| Persistence | Written control values are "applied and remembered". No periodic rewrite is needed |

### Addressing

Atrea writes registers as a type letter plus an index, for example `H10708`, using "extended"
addressing (coils `#000001…`, discrete `#100001…`, input `#300001…`, holding `#400001…`).
Existing open-source clients send the index **directly as the PDU address** (for example PDU
address 10700 for `H10700`). We follow that, and the M1 probe confirms it **(verify)**.

| Prefix | Modbus table | Read FC | Write FC |
|--------|--------------|---------|----------|
| `C` | Coils | 01 | 05 (single) |
| `D` | Discrete inputs | 02 | — |
| `I` | Input registers | 04 | — |
| `H` | Holding registers | 03 | 06 (single), 16 (multiple) |

### Data encoding

| Kind | Encoding | Example |
|------|----------|---------|
| Temperature | 16-bit two's complement, ×0.1 °C. `65036…65535` = −50.0…−0.1 °C. `1…1300` = 0.1…130.0 °C | `225` → 22.5 °C, `65486` → −5.0 °C |
| Temperature "not connected" | Sentinel values around 126.0–127.0 °C reported by the community **(verify)** | shown as "—" |
| Voltage outputs/inputs | U = value / 1000 V | `H10200 = 6500` → 6.5 V |
| Flow | m³/h, unscaled | `I11602 = 180` → 180 m³/h |
| Enums | unsigned integers, see tables | |

## Configuration registers (read-only for us)

These describe how the unit was commissioned. **Atrea: "The values of these indices must not be
changed!"** They're read at connect time (poll group G5) and drive validation and UI.

| Index | Meaning | Values |
|-------|---------|--------|
| `H10510` | Fan control method | 0 direct speed (power 12–100 %), 1 constant flow (1–100 % of flow), 2 constant pressure (0/1/2), 3 external via IN1/IN2 (power read-only), 4 constant flow R_5 (enumerated) |
| `H10501` | Orientation | 0 not commissioned (!), 1 supply = M1, 2 supply = M2 |
| `H10503` | Heater | 0 none, 1–5 heater type |
| `H10507` | Cooler | 0 none, 1–2 cooler type |
| `H10515` | Temperature control sensor | 0 room/extract, 1 supply, 2 automatic by season |
| `H11700` | Circulation damper fitted | 0/1 |
| `C10508` | VAV box ventilation mode | 0/1 |
| `C10509` | (needed for mode 3 availability) | 0/1 **(verify meaning)** |
| `H11800` | Bypass fitted | 0/1 |
| `H10910` | Filter replacement period | 0–365 days |

## Monitoring registers

### Control state ("in effect")

| Index | Meaning | Values |
|-------|---------|--------|
| `H10700` | Power: control source | 0 Manual, 1 Schedule, 2 Temporary |
| `H10701` | Mode: control source | same |
| `H10702` | Temperature: control source | same |
| `H10703` | Zone: control source | same |
| `H10704` | Requested power in effect | depends on `H10510` (see [Power](#power-values)) |
| `H10705` | Requested mode in effect | 0 Off, 1 Automatic, 2 Ventilation, 3 Circulation + ventilation, 4 Circulation, 5 Night precooling, 6 Disbalance, 7 Overpressure |
| `H10706` | Requested temperature in effect | 100–400 → 10.0–40.0 °C |
| `H10707` | Requested zone in effect | 0 zone 1, 1 zone 2, 2 zones 1+2 |
| `I11401` | Current season | 0 heating (TS), 1 non-heating (NTS) |

### Temperatures

| Index | Sensor | Meaning |
|-------|--------|---------|
| `I10211` | T-ODA | Outdoor air |
| `I10212` | T-SUP | Supply air (to rooms) |
| `I10213` | T-ETA | Extract air (from rooms) |
| `I10214` | T-EHA | Exhaust air (to outside) |
| `I10215` | T-IDA | Indoor air (regulation reference) |
| `I11420` | — | Averaged T-ODA (used for automatic season switching) |
| `I10207` | — | CP-Touch controller temperature |

### Airflow (units with flow measurement)

| Index | Meaning |
|-------|---------|
| `I11600` | Requested supply flow (SUP), m³/h |
| `I11601` | Requested extract flow (ETA), m³/h |
| `I11602` | Actual supply flow (SUP), m³/h |
| `I11603` | Actual extract flow (ETA), m³/h |

> One community template has 11601 and 11602 swapped. Atrea's document matches the table above.

### Outputs

| Index | Meaning |
|-------|---------|
| `H10200` | M1 fan control voltage (/1000 V). Fan runs when > 1000 |
| `H10201` | M2 fan control voltage (/1000 V) |
| `H10203` | Heater regulation. Heating active when > 0 |
| `H10205` | "SB" output, a **candidate** for bypass damper state **(verify)** |
| `C10200` / `C10201` | Water heater pump / valve |
| `C10215` / `C10216` | Heat pump heating / cooling signal |

### Unit clock

| Index | Meaning |
|-------|---------|
| `I0x0004` … `I0x0009` | year, month, day, hour, minute, second |

### Alarms (A) and warnings (U) — discrete inputs

Read as two batches: `D11100–D11149` and `D11150–D11184`. The full table lives in code
(`components/core/rd5/alarms.cpp`) and is generated from this list:

| Index | Description | Sev |
|-------|-------------|-----|
| D11100 | Unit overheating | A |
| D11101 | Orientation not set | A |
| D11102 | Heater type not set | A |
| D11103 | 2nd frost protection | A |
| D11104 | STP contact active | A |
| D11105 / D11106 | DP1 / DP2 pressure gauge failure | A |
| D11107–D11111 | TU1, TU2, TEa, TEb, TA2 sensor failure | A |
| D11112 | Communication failure with RD-IO | A |
| D11114 | Unbalanced flow | A |
| D11115 | 1st frost protection | A |
| D11116 | Interior sensor failure | A |
| D11117 | Recuperator frost | U |
| D11118 | Recuperator defrosting | U |
| D11119 | High tariff | U |
| D11120 | Insufficient flow | U |
| D11121 | Insufficient primary heating performance | U |
| **D11122** | **Clogged filter** | U |
| D11123–D11132 | Analog input failures (IN1, IN2, INk…) | U |
| D11140 | Unit not operational | U |
| D11141 | Missing configuration file | A |
| D11143 | Insufficient preheating performance | A |
| D11144 | Unauthorised heater combination | A |
| D11145 / D11146 | DP3 / external pressure gauge failure | A |
| D11147 / D11148 | RD5-K/1, RD5-K/2 module failure | A |
| D11149 | Defrosting the CH | A |
| D11150–D11159 | TRk1–TRk5 sensor failure (module 1, 2) | A |
| D11160 | Update in progress | U |
| D11162 | Unauthorised cooling configuration | A |
| D11165 | Safe mode active | U |
| D11166 | Frost protection — capillary | A |
| D11167 | Frost protection configuration | A |
| D11168 | Incomplete learning | U |
| D11169 | T-ODA sensor failure | A |
| D11170 | T-ETA / T-IDA sensor failure | A |
| D11171 | Cooling not available | U |
| D11172 | Heating not available | A |
| D11173 | Evaporation active | U |
| D11174 | Increased performance during flooding | U |
| D11175 | Unauthorised flow settings | A |
| **D11183** | **Filter change interval reached** | U |
| D11184 | Filter test configuration | U |

## Control registers (write)

### Write registers

| Index | Meaning | Range |
|-------|---------|-------|
| `H10708` | Requested power | depends on `H10510` |
| `H10709` | Requested mode | 0–7, subject to availability (below) |
| `H10710` | Requested temperature | 100–400 (×0.1 °C) |
| `H10711` | Requested zone | 0, 1, 2 |
| `H10700`–`H10703` | Control source per parameter | 0 Manual, 1 Schedule, 2 Temporary |
| `C10005` | Reset resettable alarms | write 1 |
| `C10007` | Reset filter-change interval | write 1 |

Registers we **read but never write**: `H11401` (season setting: 0 HS, 1 NHS, 2 auto by T-ODA,
3 auto + heat gain) is documented as writable. Changing it affects the unit's heating logic, so
it stays read-only unless a later ADR decides otherwise. The BMS temperature inputs
(`C10510`, `H10213`, `H10514`, `H10214`) are out of scope. Using them needs a service-parameter
change, and they must be refreshed every 90 s or the unit raises a sensor fault.

### Power values

| `H10510` | Fan control | Allowed `H10708` values |
|----------|-------------|-------------------------|
| 0 | Direct speed | 0 = off, 12–100 = % speed |
| 1 | Constant flow | 0 = off, 1–100 = % of the unit's flow range |
| 2 | Constant pressure | 0 = off, 1 = lower (night), 2 = higher (day) |
| 3 | External (IN1/IN2) | read-only: writes are rejected by the policy |
| 4 | Constant flow, R_5 units | enumerated (not expected on ECV5) |

> One community template scales power ×100. Atrea's document and the mstefany library use plain
> 0–100. We use 0–100 and confirm on the units in M1 **(verify)**.

### Mode availability

| Mode | Value | Allowed when |
|------|-------|--------------|
| Off | 0 | always |
| Automatic | 1 | `C10508 = 0` |
| Ventilation | 2 | always |
| Circulation + ventilation | 3 | `C10508 = 0` and `C10509 = 1` |
| Circulation | 4 | `C10508 = 0` and `H11700 = 1` |
| Night precooling | 5 | `I11401 = 1` (non-heating season) |
| Disbalance | 6 | `C10508 = 0` |
| Overpressure | 7 | `C10508 = 0` |

For ECV5 units without a circulation damper, modes 3 and 4 are expected to be unavailable.

### Write procedure

Atrea's rules for the control-source registers:

| Current source | To change a parameter | Effect |
|----------------|-----------------------|--------|
| Manual (0) | write the value register only | stays until the next change from any interface |
| Schedule (1) or Temporary (2) | write the value register, **then write 2** to the source register | "Temporary" lasts until the next schedule interval starts |
| any | write **0** to the source register | switch the parameter to Manual |
| Manual | write **1** to the source register | hand the parameter back to the unit's weekly schedule |

Firmware sequence for one parameter change (each step in its own poll slot, so the 5 s spacing
holds for writes too; implemented in `core/src/policy/control_job.cpp`):

1. Read the control batch (`H10700` ×8: sources and values in effect) fresh, and check the
   request against WritePolicy ([ADR-0006](adr/0006-write-allow-list.md)).
2. Write the value register (`H1070(x+8)`, i.e. `H10708…H10711`).
3. If the source was 1 or 2, write 2 to the source register.
4. Read the control batch again and compare the in-effect value (`H1070(x+4)`) with the target
   (read-back), in every following slot until it matches or the job's 90 s deadline passes.
5. Report the result. Record it in the audit log.

Changes may not show while the unit is in a forced state (start-up, run-down, defrost). The job
then retries the read-back until its deadline.

## Poll groups

The 5 s spacing rule limits each unit to **12 batches a minute**. The plan uses about 10 and
leaves headroom for writes and read-backs:

| Group | Batches (per unit) | FC | Interval | Batches/min |
|-------|--------------------|----|----------|-------------|
| G1 | `H10700`–`H10707` (8 registers) | 03 | 20 s | 3 |
| G2 | `I10211`–`I10215` (5 registers) | 04 | 20 s | 3 |
| G3 | `I11401`–`I11420` (20 registers: season + avg T-ODA); `I11600`–`I11603`; `H10200`–`H10205` | 04/03 | 90 s | 2 |
| G4 | `D11100`–`D11149`; `D11150`–`D11184` | 02 | 60 s | 2 |
| G5 | configuration list above; clock `I0x0004`–`I0x0009` | 03/04/01 | at connect + 6 h | ~0 |
| — | Writes and read-backs | 06/03 | on demand | ≤ 2 |

Reading both units happens in parallel because the rule applies to each unit. Values are
therefore up to about 20 s old, and the UI shows when each was last read. M1 tests whether
single-register requests are exempt from the spacing rule (Atrea mentions only multi-index
batches). If they are, the intervals can be tightened later.

## What Modbus does *not* provide (RD5)

- **Weekly programme contents.** No registers for schedule intervals. Neither Atrea nor any
  community project exposes them. Consequences are in [05-scheduling.md](05-scheduling.md).
- **Bypass damper position.** Only "bypass fitted" (`H11800`). `H10205` is a candidate **(verify)**.
- **Filter days remaining.** Only the period (`H10910`), the warning (`D11183`) and the reset (`C10007`).
