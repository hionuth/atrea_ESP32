# Research sources

Sources used for the RD5 register map and behaviour. Third-party documents are **linked, not
copied** into this repository (copyright belongs to their owners). Facts taken from them (register
numbers, value ranges) are summarised in [04-modbus-interface.md](../04-modbus-interface.md).

## Manufacturer (authoritative)

| Document | Notes |
|----------|-------|
| [Atrea — Modbus communication – RD5, aMotion (EN, v04, issue 2025-04-25)](https://atrea.eu/_files/documents/modbus-comm-amot-rd5-en-v04_843.pdf) | Connection details, enabling Modbus (3.15.1), RD5 control, monitoring and alarm registers, write procedure with Manual/Schedule/Temporary. **Primary source** |
| [Atrea — Index table for Modbus TCP – RD5 control system (2021), hosted by TapHome](https://taphome.com/compatibility/devices/atrea-rd5-air-recovery/manufacturer/RD5_parameters_EN.pdf) | Full list including service parameters, outputs, inputs, reset coils (`C10005`, `C10007`) |
| [Atrea documents page](https://atrea.eu/en/documents/) | Index of manuals, including the CZ version of the Modbus document |
| *DUPLEX EC5, ECV5 brochure (issue 04/2016)* | Supplied by the owner. Confirms Modbus TCP over the RD5 Ethernet port, and the unit specifications |

## Community projects (cross-checks)

| Project | License | What it contributed |
|---------|---------|---------------------|
| [mstefany/atrea-modbus](https://github.com/mstefany/atrea-modbus) | Apache-2.0 | Typed RD5 register map, write sequence (value, then source = 2), note that service parameters must not be written |
| [mstefany/ha-atrea](https://github.com/mstefany/ha-atrea) | Apache-2.0 | Poll cadence in practice, the "let only one client control the unit" advice |
| [petr-tichy/atrea-ha](https://github.com/petr-tichy/atrea-ha) | README says Apache-2.0, **no LICENSE file**: reference only, no code reuse | Observations: single TCP connection, about 0.25 s per request, write timing, `H10714–H10717` not writable |
| [TapHome — Atrea RD5 integration](https://taphome.com/en/compatibility/atrea-rd5-air-recovery/) | not stated | Setup steps. Note that it uses a ×100 power scale that disagrees with Atrea |
| [JurajNyiri/pyatrea](https://github.com/JurajNyiri/pyatrea) | MIT | RD5 HTTP interface: `login.cgi` (md5 magic), `xml.xml` read, `xml.cgi` write. No schedule-interval support |
| [JurajNyiri/HomeAssistant-Atrea](https://github.com/JurajNyiri/HomeAssistant-Atrea) | Apache-2.0 | Uses pyatrea. Program switching only (Manual/Weekly/Temporary) |
| [LM1LC3N7/gladys-atrea](https://github.com/LM1LC3N7/gladys-atrea) | Apache-2.0 | Confirms schedules aren't supported via the web interface |

## Where sources disagree

| Topic | Disagreement | Resolution |
|-------|--------------|------------|
| Power scale | TapHome ×100, others plain 0–100 | Atrea doc: plain 0–100. Verify in M1 (Q2) |
| Zone encoding `H10707` | TapHome: 0 = both zones. Others: 0 = zone 1, 2 = both | Atrea doc: 0 = zone 1, 1 = zone 2, 2 = 1+2 |
| Airflow `I11601`/`I11602` | TapHome has them swapped | Atrea doc: 11601 = requested ETA, 11602 = actual SUP |
| Writing to a parameter on schedule | Some write source = 0, others 2 | Atrea doc: write value, then source = 2 (Temporary) |
| Writing service parameters | TapHome writes some | Atrea: "must not be changed". We never write them |
| Temperature sentinel | 126.0 vs 127.0 °C | Verify in M1 (Q7) |
