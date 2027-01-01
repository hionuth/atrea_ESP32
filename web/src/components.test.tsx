// SPDX-License-Identifier: Apache-2.0
import { render } from "preact-render-to-string";
import { describe, expect, it } from "vitest";

import { parseRoute } from "./app";
import { Dashboard } from "./components/Dashboard";
import { Login } from "./components/Login";
import { UnitCard } from "./components/UnitCard";
import { UnitDetail } from "./components/UnitDetail";
import { makeUnit } from "./test-fixtures";

describe("routing", () => {
  it("parses hash routes", () => {
    expect(parseRoute("#/unit/2")).toEqual({ page: "unit", id: 2 });
    expect(parseRoute("")).toEqual({ page: "dashboard" });
    expect(parseRoute("#/unit/x")).toEqual({ page: "dashboard" });
  });
});

describe("components", () => {
  it("renders a unit card with headline values and a link to its detail", () => {
    const html = render(<UnitCard unit={makeUnit()} />);
    expect(html).toContain('href="#/unit/1"');
    expect(html).toContain("35%");
    expect(html).toContain("Ventilation");
    expect(html).toContain("-5.5 °C");
    expect(html).toContain("status-ok");
  });

  it("shows alarms on the detail page and hides airflow when not measured", () => {
    const html = render(
      <UnitDetail unit={makeUnit({ alarms: [{ id: "D11122", severity: "warning", description: "Clogged filter" }] })} />,
    );
    expect(html).toContain("Clogged filter");
    expect(html).toContain("Outdoor air (ODA)");
    expect(html).not.toContain("Airflow");
    expect(render(<UnitDetail unit={undefined} />)).toContain("Unit not found");
  });

  it("lists only enabled units and shows loading first", () => {
    expect(render(<Dashboard units={null} />)).toContain("Loading");
    const html = render(<Dashboard units={[makeUnit(), makeUnit({ id: 2, name: "Spare", enabled: false })]} />);
    expect(html).toContain("DUPLEX 280 ECV5");
    expect(html).not.toContain("Spare");
  });

  it("never uses inline style attributes (the device CSP forbids them)", () => {
    const pages = [
      render(<Login onSignedIn={() => undefined} />),
      render(<UnitCard unit={makeUnit()} />),
      render(<UnitDetail unit={makeUnit()} />),
    ];
    for (const html of pages) {
      expect(html).not.toContain("style=");
    }
  });
});
