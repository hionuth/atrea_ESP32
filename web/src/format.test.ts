// SPDX-License-Identifier: Apache-2.0
import { describe, expect, it } from "vitest";

import {
  formatAge,
  formatMode,
  formatSeason,
  formatSource,
  formatTemperature,
  formatUptime,
  formatVolts,
  formatZone,
  statusLabel,
  unitStatus,
} from "./format";
import { makeUnit } from "./test-fixtures";

describe("formatTemperature", () => {
  it("formats with one decimal", () => {
    expect(formatTemperature(14.3)).toBe("14.3 °C");
    expect(formatTemperature(-5)).toBe("-5.0 °C");
  });
  it("renders missing values as a dash", () => {
    expect(formatTemperature(null)).toBe("—");
    expect(formatTemperature(Number.NaN)).toBe("—");
  });
});

describe("labels", () => {
  it("maps API values to readable text", () => {
    expect(formatMode("night-precooling")).toBe("Night precooling");
    expect(formatMode("future-mode")).toBe("future-mode");
    expect(formatSource("temporary")).toBe("Temporary");
    expect(formatSeason("non-heating")).toBe("Non-heating season");
    expect(formatSeason(null)).toBe("—");
    expect(formatZone("both")).toBe("Zones 1 + 2");
    expect(formatVolts(4800)).toBe("4.8 V");
  });
  it("formats ages and uptimes", () => {
    expect(formatAge(null)).toBe("never");
    expect(formatAge(2)).toBe("just now");
    expect(formatAge(40)).toBe("40 s ago");
    expect(formatAge(600)).toBe("10 min ago");
    expect(formatAge(7200)).toBe("2 h ago");
    expect(formatUptime(300)).toBe("5 min");
    expect(formatUptime(3900)).toBe("1 h 5 min");
    expect(formatUptime(90000)).toBe("1 d 1 h");
  });
});

describe("unitStatus", () => {
  it("is ok for a healthy unit", () => {
    expect(unitStatus(makeUnit())).toBe("ok");
    expect(statusLabel(makeUnit())).toBe("Online");
  });
  it("reports offline with the reason, or connecting before first contact", () => {
    expect(unitStatus(makeUnit({ online: false }))).toBe("offline");
    expect(statusLabel(makeUnit({ online: false, last_error: "timeout" }))).toBe("Offline (timeout)");
    expect(statusLabel(makeUnit({ online: false, last_error: "ok" }))).toBe("Connecting…");
  });
  it("ranks alarms above warnings", () => {
    const warning = { id: "D11122", severity: "warning" as const, description: "Clogged filter" };
    const alarm = { id: "D11100", severity: "alarm" as const, description: "Unit overheating" };
    expect(unitStatus(makeUnit({ alarms: [warning] }))).toBe("warning");
    expect(unitStatus(makeUnit({ alarms: [warning, alarm] }))).toBe("alarm");
    expect(unitStatus(makeUnit({ stale: true }))).toBe("warning");
    expect(statusLabel(makeUnit({ stale: true }))).toBe("Data is stale");
    expect(unitStatus(makeUnit({ enabled: false }))).toBe("disabled");
  });
});
