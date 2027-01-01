# RD5 web UI observations

Reference readings from the units' own web interface, used to cross-check the Modbus probe
in M1. No IPs or serial numbers are recorded here (public repository, see ADR-0009).

## DUPLEX 380 ECV5 — home page, 2027-01-01 (UI language: Romanian)

| Web UI tile (RO) | Meaning | Value shown | Expected Modbus source |
|------------------|---------|-------------|------------------------|
| Controlul unitatii | Control source | Program (weekly schedule) | `H10700`/`H10701` = 1 |
| Putere actuala | Power in effect | 35 % | `H10704` = 35 (confirms plain 0–100 scale if so, Q2) |
| Mod curent | Mode in effect | Ventilatie (Ventilation) | `H10705` = 2 |
| Zona | Zone in effect | "Partea din fata" (front part, a user-named zone) | `H10707` (0/1/2, check which) |
| Temperatura ceruta | Requested temperature | 24.0 °C | `H10706` = 240 |
| Temperatura exterioara | Outdoor (T-ODA) | 14.3 °C | `I10211` = 143 |
| Temperatura interioara | Indoor (T-IDA) | 21.0 °C | `I10215` = 210 |
| Temperatura aer introdus | Supply (T-SUP) | 20.4 °C | `I10212` = 204 |

Other observations:

- The home page has separate entries for the heating-season programme ("Program sezon incalzire")
  and the non-heating-season programme ("Program sezon fara incalzire"). These are the unit-side
  schedules that Mode B1 relies on.
- The unit is running on its weekly schedule (Program). Enabling Mode A will switch it to Manual
  (see [05-scheduling.md](../05-scheduling.md)).
- Zones are in use, with user-defined names. The ESP32 UI should read zone names if they are
  available (the RD5 web interface keeps user labels in `config/texts.xml`). Over Modbus only
  the zone number is available.
