// SPDX-License-Identifier: Apache-2.0
import type { ControlSource, Unit } from "./types";

/** Formats a temperature for display; `null` (no sensor / stale) renders as an em dash. */
export function formatTemperature(celsius: number | null): string {
  if (celsius === null || !Number.isFinite(celsius)) {
    return "—";
  }
  return `${celsius.toFixed(1)} °C`;
}

const MODES: Record<string, string> = {
  off: "Off",
  automatic: "Automatic",
  ventilation: "Ventilation",
  "circulation+ventilation": "Circulation + ventilation",
  circulation: "Circulation",
  "night-precooling": "Night precooling",
  disbalance: "Disbalance",
  overpressure: "Overpressure",
};

export const formatMode = (mode: string): string => MODES[mode] ?? mode;

const SOURCES: Record<ControlSource, string> = {
  manual: "Manual",
  schedule: "Schedule",
  temporary: "Temporary",
};

export const formatSource = (source: ControlSource): string => SOURCES[source] ?? source;

export function formatSeason(season: Unit["season"]): string {
  if (season === "heating") return "Heating season";
  if (season === "non-heating") return "Non-heating season";
  return "—";
}

export function formatZone(zone: string): string {
  return { zone1: "Zone 1", zone2: "Zone 2", both: "Zones 1 + 2" }[zone] ?? zone;
}

export function formatAge(seconds: number | null): string {
  if (seconds === null) return "never";
  if (seconds < 5) return "just now";
  if (seconds < 90) return `${seconds} s ago`;
  if (seconds < 90 * 60) return `${Math.round(seconds / 60)} min ago`;
  return `${Math.round(seconds / 3600)} h ago`;
}

export function formatVolts(millivolts: number): string {
  return `${(millivolts / 1000).toFixed(1)} V`;
}

export function formatUptime(seconds: number): string {
  const d = Math.floor(seconds / 86400);
  const h = Math.floor((seconds % 86400) / 3600);
  const m = Math.floor((seconds % 3600) / 60);
  return d > 0 ? `${d} d ${h} h` : h > 0 ? `${h} h ${m} min` : `${m} min`;
}

export type UnitStatus = "ok" | "warning" | "alarm" | "offline" | "disabled";

/** Overall state of one unit, for the status dot and card colour. */
export function unitStatus(unit: Unit): UnitStatus {
  if (!unit.enabled) return "disabled";
  if (!unit.online) return "offline";
  if (unit.alarms.some((a) => a.severity === "alarm")) return "alarm";
  if (unit.stale || unit.alarms.length > 0) return "warning";
  return "ok";
}

export function statusLabel(unit: Unit): string {
  switch (unitStatus(unit)) {
    case "disabled":
      return "Not configured";
    case "offline":
      return unit.last_error === "ok" ? "Connecting…" : `Offline (${unit.last_error})`;
    case "alarm":
      return "Alarm";
    case "warning":
      return unit.stale ? "Data is stale" : "Warning";
    default:
      return "Online";
  }
}
