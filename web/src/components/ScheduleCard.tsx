// SPDX-License-Identifier: Apache-2.0
// Mode B1 (M5): the unit runs its own weekly programme; this shows what is in effect, timed
// changes, the unit's clock, and where to edit the programme.
import { useEffect, useState } from "preact/hooks";

import { api } from "../api";
import { CLOCK_DRIFT_WARN_S, formatDrift, formatRemaining } from "../format";
import type { ControlSource, Unit, UnitScheduleStatus } from "../types";
import { describeStatus } from "./SchedulePage";

/** One line per parameter: "Follows the unit's schedule", "Temporary change, ends in 20 min", … */
export function describeSource(source: ControlSource, remainingS: number | null): string {
  switch (source) {
    case "schedule":
      return "Follows the unit's schedule";
    case "manual":
      return "Manual: kept until changed";
    case "temporary":
      return remainingS
        ? `Temporary change, back to the schedule ${formatRemaining(remainingS)}`
        : "Temporary change, back to the schedule at its next step";
  }
}

/** Mode A: what the controller's programme applies to this unit now, refreshed every 30 s. */
function ControllerSchedule({ unit }: { unit: Unit }) {
  const [status, setStatus] = useState<UnitScheduleStatus | undefined>(undefined);
  useEffect(() => {
    const load = () =>
      api.schedule().then(
        (s) => setStatus(s.units[unit.id - 1]?.status),
        () => undefined,
      );
    void load();
    const timer = setInterval(load, 30_000);
    return () => clearInterval(timer);
  }, [unit.id]);
  return (
    <section class="card">
      <h2>Schedule</h2>
      <p>{status ? describeStatus(status, true) : "Loading…"}</p>
      <p class="muted small">
        This controller runs the unit's weekly programme. <a href="#/schedule">Edit the programmes →</a>
      </p>
    </section>
  );
}

export function ScheduleCard({ unit }: { unit: Unit }) {
  if (unit.controller_schedule) return <ControllerSchedule unit={unit} />;
  const c = unit.control;
  const drift = unit.clock_drift_s;
  const driftWarning = drift !== null && Math.abs(drift) > CLOCK_DRIFT_WARN_S;
  return (
    <section class="card">
      <h2>Schedule</h2>
      {c ? (
        <dl class="rows">
          <div class="row">
            <dt>Power</dt>
            <dd>{describeSource(c.sources.power, unit.overrides.power)}</dd>
          </div>
          <div class="row">
            <dt>Mode</dt>
            <dd>{describeSource(c.sources.mode, unit.overrides.mode)}</dd>
          </div>
        </dl>
      ) : (
        <p class="muted">No data yet.</p>
      )}
      {driftWarning && (
        <p class="error" role="alert">
          The unit's clock is {formatDrift(drift)}, so its schedule switches at the wrong time. Set the clock on the
          unit's control panel.
        </p>
      )}
      <p class="muted small">
        The unit runs its own weekly programmes (heating and non-heating season).
        {unit.host && (
          <>
            {" "}
            Edit them in the{" "}
            <a href={`http://${unit.host}/`} target="_blank" rel="noopener noreferrer">
              unit's web interface ↗
            </a>{" "}
            or on its control panel.
          </>
        )}
      </p>
    </section>
  );
}
