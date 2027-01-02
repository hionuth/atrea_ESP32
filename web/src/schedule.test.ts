// SPDX-License-Identifier: Apache-2.0
import { describe, expect, it } from "vitest";

import { copyDay, emptyWeek, normalized, validateSchedule, validateWeek } from "./schedule-edit";
import type { ScheduleConfig, SwitchPoint } from "./types";

const point = (t: string, p = 40, m = 2): SwitchPoint => [t, p, m];

function config(): ScheduleConfig {
  const week = emptyWeek();
  week[0] = [point("08:00", 20), point("06:30", 50)];
  return {
    season_source: "unit",
    manual_season: "heating",
    heating_from: "10-01",
    heating_to: "04-30",
    units: [
      { enabled: true, programs: { heating: week, "non-heating": emptyWeek() } },
      { enabled: false, programs: { heating: emptyWeek(), "non-heating": emptyWeek() } },
    ],
  };
}

describe("week editor helpers", () => {
  it("copies a day to other days without sharing the arrays", () => {
    const week = emptyWeek();
    week[0] = [point("06:30")];
    const copied = copyDay(week, 0, [0, 1, 2, 3, 4]);
    expect(copied[4]).toEqual([point("06:30")]);
    expect(copied[5]).toEqual([]);
    copied[1]?.push(point("22:00"));
    expect(copied[2]).toHaveLength(1); // independent copies
    expect(week[1]).toEqual([]); // the original is unchanged
  });

  it("sorts days before sending and validates like the controller", () => {
    const c = config();
    expect(normalized(c).units[0]?.programs.heating[0]?.map((p) => p[0])).toEqual(["06:30", "08:00"]);
    expect(validateSchedule(c)).toBeNull();
    const week = emptyWeek();
    week[2] = [point("06:30"), point("06:30")];
    expect(validateWeek(week, "Heating")).toContain("same time");
    week[2] = [point("")];
    expect(validateWeek(week, "Heating")).toContain("time is missing");
    week[2] = [point("06:30", 120)];
    expect(validateWeek(week, "Heating")).toContain("0 to 100");
    week[2] = Array.from({ length: 9 }, (_, i) => point(`0${i}:00`));
    expect(validateWeek(week, "Heating")).toContain("at most 8");
    expect(validateSchedule({ ...c, season_source: "dates", heating_from: "1 Oct" })).toContain("MM-DD");
  });
});
