// SPDX-License-Identifier: Apache-2.0
import type { Unit } from "./types";

export function makeUnit(overrides: Partial<Unit> = {}): Unit {
  return {
    id: 1,
    name: "DUPLEX 280 ECV5",
    enabled: true,
    online: true,
    last_error: "ok",
    age_s: 3,
    stale: false,
    control: {
      sources: { power: "schedule", mode: "schedule", temperature: "schedule", zone: "schedule" },
      power: 35,
      mode: "ventilation",
      temperature: 24,
      zone: "zone1",
    },
    sensors: { outdoor: -5.5, supply: 19.8, extract: 21.8, exhaust: 7.4, indoor: 21.5, outdoor_average: 2 },
    season: "heating",
    airflow: { supply_requested: 0, extract_requested: 0, supply_actual: 0, extract_actual: 0 },
    outputs: { m1_mv: 4800, m2_mv: 4800, heating: false },
    config: { fan_control: "direct-speed", bypass_fitted: true, circulation_damper: false, filter_period_days: 180 },
    controls: { enabled: true, power: { kind: "percent", min: 12, max: 100 }, modes: ["off", "automatic", "ventilation"] },
    host: "192.0.2.10",
    controller_schedule: false,
    overrides: { power: null, mode: null },
    clock_drift_s: 4,
    alarms: [],
    clock: "2027-01-04T12:00:00",
    ...overrides,
  };
}
