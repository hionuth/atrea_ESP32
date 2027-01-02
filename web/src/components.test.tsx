// SPDX-License-Identifier: Apache-2.0
import { render } from "preact-render-to-string";
import { describe, expect, it } from "vitest";

import { parseRoute } from "./app";
import { Dashboard } from "./components/Dashboard";
import { Diagnostics } from "./components/Diagnostics";
import { Login } from "./components/Login";
import { describeJob, sourceChoice } from "./components/Controls";
import { describeSource } from "./components/ScheduleCard";
import { describePoint, describeStatus, SchedulePage } from "./components/SchedulePage";
import { formatDrift, formatRemaining } from "./format";
import { describeAudit, precheckImage, Settings } from "./components/Settings";
import { Setup } from "./components/Setup";
import { UnitCard } from "./components/UnitCard";
import { UnitDetail } from "./components/UnitDetail";
import { makeUnit } from "./test-fixtures";
import type { ControlSource } from "./types";

describe("routing", () => {
  it("parses hash routes", () => {
    expect(parseRoute("#/unit/2")).toEqual({ page: "unit", id: 2 });
    expect(parseRoute("")).toEqual({ page: "dashboard" });
    expect(parseRoute("#/unit/x")).toEqual({ page: "dashboard" });
    expect(parseRoute("#/settings")).toEqual({ page: "settings" });
    expect(parseRoute("#/diagnostics")).toEqual({ page: "diagnostics" });
  });
});

describe("setup page", () => {
  it("asks for Wi-Fi, the admin account and both units", () => {
    const html = render(<Setup />);
    expect(html).toContain("Home Wi-Fi");
    expect(html).toContain("Admin account");
    expect(html).toContain("DUPLEX 280 ECV5 address");
    expect(html).toContain("DUPLEX 380 ECV5 address");
    expect(html).toContain('autocomplete="new-password"');
    expect(html).toContain("within <strong>60 seconds</strong>");
    expect(html).not.toContain("shows this setup page again");
    expect(html).not.toContain("hold its button for 10 seconds");
  });

  it("offers to keep the admin account in the Wi-Fi fallback", () => {
    const html = render(<Setup accountsExist />);
    expect(html).toContain("Reconnect Atrea");
    expect(html).toContain("keep the existing admin account");
  });
});

describe("settings page", () => {
  const noop = () => undefined;

  it("lets a viewer change only their own password", () => {
    const html = render(<Settings me={{ username: "guest", role: "viewer" }} onSignedOut={noop} />);
    expect(html).toContain("My password");
    expect(html).toContain('autocomplete="current-password"');
    expect(html).toContain("view only");
    expect(html).not.toContain("Ventilation units");
    expect(html).not.toContain("Users");
    expect(html).not.toContain("Firmware");
    expect(html).not.toContain("Backup");
    expect(html).not.toContain("Certificate");
    expect(html).not.toContain("diagnostics");
  });

  it("gives an admin the unit addresses and user management", () => {
    const html = render(<Settings me={{ username: "owner", role: "admin" }} onSignedOut={noop} />);
    expect(html).toContain("My password");
    expect(html).toContain("Ventilation units");
    expect(html).toContain("DUPLEX 380 ECV5 address");
    expect(html).toContain("Save and restart");
    expect(html).toContain("<h2>Users</h2>");
    expect(html).toContain("<h2>Firmware</h2>");
    expect(html).toContain("Allow an older version");
    expect(html).toContain("Time zone (POSIX TZ)");
    expect(html).toContain("Export settings");
    expect(html).toContain("<h2>Certificate</h2>");
    expect(html).toContain("Allow control of the units");
    expect(html).toContain("<h2>Change log</h2>");
    expect(html).toContain(">This controller</button>");
    expect(html).toContain('href="#/diagnostics"');
  });
});

describe("unit control", () => {
  const admin = { username: "owner", role: "admin" as const };

  it("is offered to admins only, within what the unit allows", () => {
    const unit = makeUnit();
    const html = render(<UnitDetail unit={unit} me={admin} />);
    expect(html).toContain("<h2>Control</h2>");
    expect(html).toContain('max="100"');
    expect(html).toContain('aria-pressed="true"'); // the fixture runs on its schedule: Schedule lit
    expect(html).toContain(">Manual</button>");
    expect(html).not.toContain("circulation");
    expect(render(<UnitDetail unit={unit} me={{ username: "guest", role: "viewer" }} />)).not.toContain("Set power");
  });

  it("explains when control is off or not possible yet", () => {
    const off = makeUnit({ controls: { enabled: false, power: null, modes: [] } });
    expect(render(<UnitDetail unit={off} me={admin} />)).toContain("Control is switched off");
    expect(render(<UnitDetail unit={makeUnit({ controls: null })} me={admin} />)).toContain("configuration has been read");
    const pressure = makeUnit({ controls: { enabled: true, power: { kind: "levels", max: 2 }, modes: ["off"] } });
    expect(render(<UnitDetail unit={pressure} me={admin} />)).toContain("High (day)");
  });

  it("lights Schedule or Manual and explains a temporary change", () => {
    expect(sourceChoice("manual").selected).toBe("manual");
    expect(sourceChoice("schedule").selected).toBe("schedule");
    const temporary = sourceChoice("temporary");
    expect(temporary.selected).toBe("schedule");
    expect(temporary.note).toContain("Tap Schedule to return now");
  });

  it("describes jobs and audit entries", () => {
    const job = { id: 1, state: "failed" as const, action: "power", value: 60, previous: 35, reason: "the unit didn't answer", user: "owner" };
    expect(describeJob(job)).toBe("Failed: the unit didn't answer.");
    expect(describeJob({ ...job, state: "succeeded", reason: "" })).toContain("confirmed");
    const entry = { time: null, uptime_s: 60, user: "owner", unit: 1, action: "power", value: 60, previous: 35, result: "succeeded" as const };
    expect(describeAudit(entry)).toBe("power 35 → 60");
    expect(describeAudit({ ...entry, action: "mode", value: 0, previous: 2 })).toBe("mode ventilation → off");
    expect(describeAudit({ ...entry, action: "control-source", parameter: "power", value: 1, previous: 0 })).toBe(
      "power source manual → schedule",
    );
  });
});

const controlWith = (power: ControlSource, mode: ControlSource) => ({
  sources: { power, mode, temperature: "schedule" as const, zone: "schedule" as const },
  power: 35,
  mode: "ventilation",
  temperature: 24,
  zone: "zone1",
});

describe("schedule (Mode B1)", () => {
  it("shows what is in effect, timed changes and where to edit the programme", () => {
    const unit = makeUnit({
      control: controlWith("temporary", "schedule"),
      overrides: { power: 1500, mode: null },
    });
    const html = render(<UnitDetail unit={unit} me={{ username: "guest", role: "viewer" }} />);
    expect(html).toContain("<h2>Schedule</h2>");
    expect(html).toContain("back to the schedule in 25 min");
    expect(html).toContain("Follows the unit");
    expect(html).toContain('href="http://192.0.2.10/"');
    expect(html).not.toContain("clock is");  // 4 s drift: fine
    const drifting = render(<UnitDetail unit={makeUnit({ clock_drift_s: -400 })} />);
    expect(drifting).toContain("clock is 7 min slow");
  });

  it("offers durations only while the schedule is in charge", () => {
    const admin = { username: "owner", role: "admin" as const };
    expect(render(<UnitDetail unit={makeUnit()} me={admin} />)).toContain("For 1 hour");
    const manual = makeUnit({
      control: controlWith("manual", "manual"),
    });
    expect(render(<UnitDetail unit={manual} me={admin} />)).not.toContain("For 1 hour");
  });

  it("formats remaining time, drift and sources", () => {
    expect(formatRemaining(59)).toBe("in 1 min");
    expect(formatRemaining(3900)).toBe("in 1 h 5 min");
    expect(formatRemaining(7200)).toBe("in 2 h");
    expect(formatDrift(45)).toBe("45 s fast");
    expect(formatDrift(-400)).toBe("7 min slow");
    expect(describeSource("temporary", null)).toContain("at its next step");
    expect(describeSource("manual", null)).toContain("Manual");
  });
});

describe("schedule (Mode A)", () => {
  it("describes what the controller applies now", () => {
    const status = {
      running: true,
      waiting: "",
      season: "heating" as const,
      active: { weekday: 0, time: "06:30", power: 50, mode: 2 },
      next: { weekday: 0, time: "08:00", power: 20, mode: 2 },
      override: "app" as const,
      override_s: 900,
    };
    expect(describePoint(status.active)).toBe("Monday 06:30: 50 %, Ventilation");
    const text = describeStatus(status, true);
    expect(text).toContain("Now Monday 06:30: 50 %");
    expect(text).toContain("programme back in 15 min");
    expect(text).toContain("next Monday 08:00: 20 %");
    expect(describeStatus({ ...status, running: false, waiting: "the clock isn't synced yet" }, true)).toBe(
      "Waiting: the clock isn't synced yet.",
    );
    expect(describeStatus(status, false)).toContain("runs its own programme");
  });

  it("shows the controller's programme on the unit page and hides the source switch", () => {
    const unit = makeUnit({ controller_schedule: true });
    const html = render(<UnitDetail unit={unit} me={{ username: "owner", role: "admin" }} />);
    expect(html).toContain("This controller runs the unit");
    expect(html).toContain('href="#/schedule"');
    expect(html).not.toContain(">Manual</button>");
    expect(html).toContain("Until the next switch point");
    expect(render(<SchedulePage me={{ username: "owner", role: "admin" }} units={null} controllerMode />)).toContain(
      "Loading",
    );
  });
});

describe("diagnostics page", () => {
  it("is for admins only", () => {
    expect(render(<Diagnostics me={{ username: "guest", role: "viewer" }} />)).toContain("available to admins");
    const html = render(<Diagnostics me={{ username: "owner", role: "admin" }} />);
    expect(html).toContain("<h2>Last crash</h2>");
    expect(html).toContain("<h2>Recent log</h2>");
  });
});

describe("firmware upload", () => {
  it("refuses files that can't be firmware before uploading them", async () => {
    expect(await precheckImage(new Blob([new Uint8Array([0xe9, 0x06, 0x02])]))).toBeNull();
    expect(await precheckImage(new Blob(["%PDF-1.7"]))).toMatch(/not a firmware image/);
    expect(await precheckImage(new Blob([new Uint8Array(0x1c0001)]))).toMatch(/too large/);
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
      render(<Setup />),
    ];
    for (const html of pages) {
      expect(html).not.toContain("style=");
    }
  });
});
