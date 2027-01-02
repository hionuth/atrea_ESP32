# 05 — Scheduling

Phase 3 adds weekly ventilation programmes for the **heating season** and the **non-heating
season**. A configuration setting, `schedule.mode`, selects who runs the schedule
([ADR-0005](adr/0005-dual-schedule-modes.md)):

| Setting | Who runs the schedule | Who defines it |
|---------|-----------------------|----------------|
| **A — ESP32** | ESP32 firmware, units in Manual | ESP32 web UI |
| **B — Unit** | Each RD5 unit's own weekly programme | See B1 and B2 below |

## The constraint that shapes this

The RD5 **Modbus map has no registers for the weekly programme**. You can only read or set the
*control source* (`H10700–H10703`: Manual / Schedule / Temporary) and the values in effect. We
also checked the RD5 HTTP interface as used by open-source projects (`pyatrea`,
`HomeAssistant-Atrea`, `gladys-atrea`). It too only switches between Manual / Weekly / Temporary,
and none of those projects reads or writes the programme intervals.

So Mode B splits in two:

- **B1 — unit-run, edited on the unit (available).** The units run the programme that is stored
  on them. The ESP32 shows it and adds overrides. The programme is still edited in the Atrea web
  UI or on the CP-Touch.
- **B2 — unit-run, edited from the ESP32 (deferred).** Would need reverse-engineering the RD5 web
  interface's schedule storage. **Not in the current plan**: it's in the backlog as spike S2,
  with an explicit go/no-go decision, to revisit after phase 3.

## Mode A — ESP32 runs the schedule — *implemented in M6*

Implementation: `core/schedule/program` (model, season, evaluation, storage),
`core/schedule/unit_scheduler` (run loop), `platform/schedule_service` (NVS, status, hand-back),
`GET/PUT /api/schedule`, and the app's **Schedule** page. Differences from the sketch below:
switch points carry power and mode only (no temperature: the controller never writes `H10710`
yet); in JSON a switch point is `["HH:MM", power, mode number]`.

### Data model

```text
Schedule {
  mode: A | B
  season_source: Unit | Manual | Dates
  manual_season: Heating | NonHeating           // when season_source = Manual
  heating_dates: { from: "10-01", to: "04-30" } // when season_source = Dates
  units[u] {
    enabled: bool
    programs {
      Heating:    WeekProgram
      NonHeating: WeekProgram
    }
  }
}

WeekProgram { days[Mon..Sun]: [SwitchPoint; ≤ 8] }

SwitchPoint {
  time: "HH:MM"
  power: int          // validated against the unit's H10510 range
  mode?: int          // optional; defaults to "Ventilation" (2)
  temperature?: float // optional; 10.0–40.0 °C, affects heating/bypass logic
}
```

- A switch point stays in force until the next one. If a day has none, the last switch point of
  the previous day carries over.
- The UI offers "copy day to…", "copy unit to…", and "copy heating → non-heating".
- Times are local wall-clock time (the time zone from Settings). Daylight saving needs no special
  case: a switch point in the skipped spring hour applies when the clock jumps past it, and in the
  repeated autumn hour nothing applies twice (a point only applies if it started later than the
  one last applied).

### Season selection

| `season_source` | Behaviour |
|-----------------|-----------|
| `Unit` (default) | Use the unit's own current season `I11401` (the unit may switch automatically on averaged outdoor temperature) |
| `Manual` | The admin picks the season in the UI |
| `Dates` | Heating season between two calendar dates, yearly |

### Taking and giving back control

- **Enabling Mode A** (Settings → Schedule → This controller; needs "Allow control"): at the first
  switch point it applies, the ESP32 writes `0` (Manual) to `H10700` (power) and `H10701` (mode)
  where they aren't Manual. The units' own weekly programme is then dormant, but it isn't deleted.
  If someone hands a unit back to its programme on the panel, that counts as an external change,
  and control is taken again at the next switch point.
- **Leaving Mode A** (switching to B, switching control off, or switching a unit's programme
  off): the ESP32 writes `1` (Schedule) to the same registers, which hands control back to the
  unit's stored programme. The pending hand-back is kept in NVS, so a restart can't lose it; a
  failed attempt is retried after a minute.

### Run loop

Every minute, and on clock sync, config change or season change:

1. Work out the season and the **intended** switch point for *now*.
2. When a new switch point becomes active, send its values through the write policy (no-op if
   already in effect).
3. **External changes are respected.** If the in-effect values differ from what the ESP32 last
   wrote (someone changed them on the CP-Touch or the Atrea web page), the ESP32 marks an
   *external override*. It leaves it alone until the next switch point, matching how the RD5's
   own "Temporary" behaves.
4. **Overrides from the ESP32 UI** ("80 % for 30 min") last until the next switch point, or
   until their duration ends; then the current switch point is applied again.

### Failure behaviour

| Situation | Behaviour |
|-----------|-----------|
| ESP32 off or crashed | Units hold the last written values (they persist). No schedule changes until the ESP32 is back. On restart, the current switch point is applied again |
| Clock not synced after boot | No schedule writes. Warning shown. Last values held |
| Unit offline | The job fails at its deadline; the current switch point is tried again a minute later. A write the policy refuses (a mode the unit doesn't offer, control off, budget) waits for the next switch point instead of repeating |
| Write budget exhausted | Schedule writes paused, alarm raised |

> Trade-off: in Mode A the schedule depends on the ESP32 being up. The safe state is "keep the
> last setting", which for a ventilation unit is acceptable. If long ESP32 outages matter more,
> Mode B keeps the schedule inside the units.

## Mode B — unit runs the schedule

### B1: available from phase 3 — *implemented in M5*

- The units keep `H10700/H10701 = 1` (Schedule). The ESP32 never switches a parameter to Manual
  on its own in this mode; an admin can still choose **Manual** explicitly on the unit page (that
  is the admin's decision, recorded in the audit log).
- The UI shows, per parameter, whether it follows the schedule, runs a temporary change (and until
  when) or is manual, and the value in effect (unit page → **Schedule**).
- **Temporary change:** the ESP32 writes the value, then `2` to the source register. The unit
  reverts by itself at its next programme interval.
- **Timed change** ("for 1 hour", 1–720 min, `duration_min`): needs the parameter on the schedule
  (refused while manual). The ESP32 keeps the end time (`policy::OverrideTracker`, in RAM) and,
  when it passes while the parameter is still Temporary, writes `1` back (a job by user "timer",
  audited). If the unit's schedule moved on first, or someone changed the parameter elsewhere,
  the timer is dropped without writing. After a restart the timer is gone and the unit's own rule
  (next interval) applies.
- **Resume schedule:** write `1` to the source register (the **Schedule** button).
- **Edit schedule:** the UI links to the unit's own web interface (`http://<unit-ip>/`) where
  the weekly programme is configured. Both seasons' programmes live there.
- **Clock check:** the unit's clock decides when its programme switches. The unit page compares
  it with the ESP32's synced local time (`model::clockDriftS`) and warns above 2 minutes. (It
  found its first drifting clock on day one: the simulator's, which stopped while the Mac slept.)

### B2: edit the unit's schedule from the ESP32 (deferred — backlog spike S2)

What we know:

- The RD5 web interface (plain **HTTP**) authenticates with `GET /config/login.cgi?magic=<md5("\r\n"+password)>`,
  reads values through `GET /config/xml.xml`, and writes through
  `GET /config/xml.cgi?auth=<token>&H<index><5-digit value>…`.
- That write path accepts generic register writes. If the programme is stored in registers
  reachable this way, the ESP32 could write it.
- The register layout for the programme is **undocumented**, may depend on firmware version,
  and one community maintainer reports that Atrea has deprecated this web interface.

Spike plan (time box: 2 days of effort):

1. On one unit, open the RD5 web UI with browser developer tools and record (HAR) the traffic
   while changing one programme interval for each season.
2. Identify the indices and value encoding. Check that the change shows on the CP-Touch.
3. Read it back through `xml.xml`, and try the round-trip on a spare interval, then restore it.
4. Decide go/no-go and write an ADR. If go: HTTP client on the ESP32 with the unit's web
   password stored encrypted, writes only on explicit "sync to unit", and a backup of the
   original programme before the first write.

Risks if it goes ahead: firmware updates could break it. The unit password would travel in a
weakly protected form on the LAN (md5 token over HTTP). And it's a second, undocumented
integration path next to Modbus. If no-go, B1 stays as Mode B.

## Mode switching summary

```mermaid
stateDiagram-v2
    [*] --> B1 : default (schedule_mode = unit)
    B1 --> A : admin selects Mode A\n(write source=0 on enabled units)
    A --> B1 : admin selects Mode B\n(write source=1 on enabled units)
    B1 --> B2 : spike S2 = go,\nfeature enabled
    B2 --> A : admin selects Mode A
```
