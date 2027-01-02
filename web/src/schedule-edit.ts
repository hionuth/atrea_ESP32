// SPDX-License-Identifier: Apache-2.0
// Editing Mode A programmes (M6): pure helpers for the week editor; the controller validates again.
import type { ScheduleConfig, SwitchPoint, WeekProgram } from "./types";

export const DAYS = ["Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"];
export const MODE_NAMES = [
  "off",
  "automatic",
  "ventilation",
  "circulation+ventilation",
  "circulation",
  "night-precooling",
  "disbalance",
  "overpressure",
];
export const MAX_POINTS = 8;

const clone = <T>(v: T): T => JSON.parse(JSON.stringify(v)) as T;

export function emptyWeek(): WeekProgram {
  return [[], [], [], [], [], [], []];
}

export function sortDay(day: SwitchPoint[]): SwitchPoint[] {
  return [...day].sort((a, b) => a[0].localeCompare(b[0]));
}

/** Copies one day's points to other days (e.g. Monday to the other weekdays). */
export function copyDay(week: WeekProgram, from: number, to: number[]): WeekProgram {
  const next = clone(week);
  for (const d of to) if (d !== from) next[d] = clone(week[from] ?? []);
  return next;
}

/** Problems a programme would be refused for, in words; null if fine. */
export function validateWeek(week: WeekProgram, season: string): string | null {
  for (let d = 0; d < 7; d++) {
    const day = week[d] ?? [];
    if (day.length > MAX_POINTS) return `${season}, ${DAYS[d]}: at most ${MAX_POINTS} switch points.`;
    const times = day.map((p) => p[0]);
    if (times.some((t) => !/^([01]\d|2[0-3]):[0-5]\d$/.test(t))) return `${season}, ${DAYS[d]}: a time is missing.`;
    if (new Set(times).size !== times.length) return `${season}, ${DAYS[d]}: two switch points at the same time.`;
    if (day.some((p) => !Number.isInteger(p[1]) || p[1] < 0 || p[1] > 100))
      return `${season}, ${DAYS[d]}: power must be 0 to 100.`;
  }
  return null;
}

export function validateSchedule(c: ScheduleConfig): string | null {
  if (c.season_source === "dates" && !(/^\d\d-\d\d$/.test(c.heating_from) && /^\d\d-\d\d$/.test(c.heating_to)))
    return "Heating season dates: use MM-DD.";
  for (const [i, u] of c.units.entries()) {
    const problem =
      validateWeek(u.programs.heating, `Unit ${i + 1}, heating season`) ??
      validateWeek(u.programs["non-heating"], `Unit ${i + 1}, non-heating season`);
    if (problem) return problem;
  }
  return null;
}

/** Days sorted, ready to send. */
export function normalized(c: ScheduleConfig): ScheduleConfig {
  const next = clone(c);
  for (const u of next.units) {
    u.programs.heating = u.programs.heating.map(sortDay);
    u.programs["non-heating"] = u.programs["non-heating"].map(sortDay);
  }
  return next;
}
