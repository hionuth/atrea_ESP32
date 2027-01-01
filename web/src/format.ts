// SPDX-License-Identifier: Apache-2.0

/** Formats a temperature for display; `null` (no sensor / stale) renders as an em dash. */
export function formatTemperature(celsius: number | null): string {
  if (celsius === null || !Number.isFinite(celsius)) {
    return "—";
  }
  return `${celsius.toFixed(1)} °C`;
}
