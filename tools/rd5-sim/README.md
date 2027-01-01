# rd5-sim

A Modbus TCP simulator of the house's two Atrea DUPLEX units with RD5 control. It lets firmware,
UI and tests progress without the real units, and it runs in CI.

It's a small, dependency-free Modbus TCP server written for this project, so that every
behaviour below is under our control. The behaviour follows
[docs/04-modbus-interface.md](../../docs/04-modbus-interface.md).

## Run

```bash
cd tools/rd5-sim
python3 -m rd5_sim                                  # both units: ecv280 on :5020, ecv380 on :5021
python3 -m rd5_sim --unit ecv380 --strict-timing    # one unit, answer "busy" on spacing violations
python3 -m rd5_sim --time-scale 60                  # 1 real minute = 1 simulated hour
python3 -m rd5_sim --disabled                       # behave like Modbus TCP = NO (accept, then close)
python3 -m rd5_sim --read-only                      # reject every write (v0.x / v1.0 tests)
python3 -m rd5_sim --alarm 11122                    # start with "clogged filter" active
python3 -m rd5_sim --host 0.0.0.0                   # reachable from the LAN (e.g. the real ESP32)
```

It binds to `127.0.0.1` by default. Modbus has no authentication, so only use `--host 0.0.0.0`
on a trusted network.

Point the probe at it: `python3 -m rd5_probe 127.0.0.1 --port 5021`.

## What it simulates

| Behaviour | Simulator |
|-----------|-----------|
| Register map | RD5 control, monitoring, configuration, alarm and clock registers |
| Control sources `H10700–H10703` | Manual / Schedule / Temporary, following Atrea's rules: on Schedule a written value waits until the client writes `2`. Temporary ends at the next switch point |
| Unit's own weekly programme | Built in, per season (heating, non-heating), same every day |
| Validation | Power range per fan-control method (`H10510`), mode availability table, temperature 100–400, zone 0–2, source 0–2 → exception 03 |
| Write allow-list | Only `H10700–H10703`, `H10708–H10711`, `C10005`, `C10007`. Anything else → exception 02, logged as REJECTED |
| Multi-register writes | Atomic: all values validated before any is applied |
| Spacing rule | Counts batches (count > 1) closer than 5 s. `--strict-timing` answers exception 06 |
| One connection | A second client is refused (or, with `--extra-connection replace`, replaces the first) |
| Modbus disabled | `--disabled` accepts TCP and closes at once, as observed on the real units |
| Unit id 0 | No answer (RD5 answers any id except 0) |
| Temperatures | Outdoor daily cycle shared by both units, heat recovery ~90 % when running, bypass in the non-heating season |
| Filter | Age vs `H10910` raises `D11183`. `C10007` resets it |
| Alarms | Any discrete alarm can be raised. `C10005` clears them |
| Statistics | reads, writes accepted/rejected with a write log, spacing violations, connections |

## Profiles

| Key | Unit | Notes |
|-----|------|-------|
| `ecv380` | DUPLEX 380 ECV5.RD5 | Seeded from its web UI: on schedule, 35 % daytime, Ventilation, 24.0 °C requested, zone 1 |
| `ecv280` | DUPLEX 280 ECV5.RD5 | Same programme. Filter 5 days from its interval, to exercise the warning |

## Assumptions to replace with real data (M1)

These are the simulator's guesses where the real behaviour is unknown. Each links to an open question
in [docs/10-open-questions.md](../../docs/10-open-questions.md):

- Fan control method `H10510 = 0` (direct speed), and power as plain 0–100 (Q2).
- A second connection is refused (Q3). A connection silent for `--idle-timeout` seconds (default
  300) is dropped. This matters after an ESP32 reset, which leaves a half-open connection behind
  (Q16).
- Single-register requests are exempt from the 5 s rule, and a violation is answered with
  exception 06 only in strict mode (Q4).
- No airflow measurement on the ECV5 units: `I11600–I11603` read 0 (Q5).
- Reads of undocumented addresses inside `C/D 10000–11999`, `I 0–15, 10000–12999` and
  `H 10000–12999` return 0. Outside those blocks, exception 02 (Q14).
- Invalid values return exception 03 and writes outside the allow-list exception 02. A real unit
  may accept writes to service parameters (Q14).
- Automatic season switches at an averaged outdoor temperature of 13 °C (Q15).
- Fan voltages `H10200/H10201` are synthetic (2 V + 0.08 V per %).

## Tests

```bash
python3 -m venv .venv && .venv/bin/pip install -r requirements-dev.txt
.venv/bin/ruff check . && .venv/bin/pytest -q
```

The suite includes an end-to-end test that runs `rd5-probe` (pymodbus client) against the simulator.
