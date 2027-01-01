// SPDX-License-Identifier: Apache-2.0
import { describe, expect, it } from "vitest";

import { formatTemperature } from "./format";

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
