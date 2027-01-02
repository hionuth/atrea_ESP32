// SPDX-License-Identifier: Apache-2.0
// Unit control for admins (M4): power, mode, control source, filter and alarm reset. Every
// change runs as a job on the controller (written, then read back); this follows it.
import { useEffect, useState } from "preact/hooks";

import { api, ApiError, type ControlReply } from "../api";
import { formatMode } from "../format";
import type { ControlSource, Job, Unit } from "../types";

const POLL_MS = 2000;
export const DURATIONS: readonly { minutes: number; label: string }[] = [
  { minutes: 0, label: "Until the next switch point" },
  { minutes: 30, label: "For 30 minutes" },
  { minutes: 60, label: "For 1 hour" },
  { minutes: 120, label: "For 2 hours" },
  { minutes: 240, label: "For 4 hours" },
];
const LEVELS = ["Off", "Low (night)", "High (day)"];

function message(err: unknown): string {
  return err instanceof ApiError ? err.message : "The controller did not answer.";
}

/** Text for a finished or running job. */
export function describeJob(job: Job): string {
  switch (job.state) {
    case "running":
      return "Sending to the unit and waiting for it to confirm…";
    case "succeeded":
      return job.reason === "already set" ? "Already set." : "Done: the unit confirmed the change.";
    case "rejected":
      return `Not sent: ${job.reason}.`;
    case "failed":
      return `Failed: ${job.reason}.`;
  }
}

export function Controls({ unit }: { unit: Unit }) {
  const controls = unit.controls;
  const c = unit.control;
  const [job, setJob] = useState<Job | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [power, setPower] = useState<number>(c?.power ?? 0);
  const [mode, setMode] = useState<string>(c?.mode ?? "");
  const [powerDuration, setPowerDuration] = useState(0);
  const [modeDuration, setModeDuration] = useState(0);
  const running = job?.state === "running";

  // Follow the job until it finishes.
  useEffect(() => {
    if (!job || job.state !== "running") return undefined;
    const timer = setInterval(() => {
      api.job(job.id).then(setJob, (err: unknown) => setError(message(err)));
    }, POLL_MS);
    return () => clearInterval(timer);
  }, [job]);

  if (!controls) {
    return (
      <section class="card">
        <h2>Control</h2>
        <p class="muted">Available once the unit's configuration has been read.</p>
      </section>
    );
  }
  if (!controls.enabled) {
    return (
      <section class="card">
        <h2>Control</h2>
        <p class="muted">
          Control is switched off. Turn on <a href="#/settings">Settings → Ventilation units → Allow control</a> to change
          the units from here.
        </p>
      </section>
    );
  }

  const send = async (action: string, call: () => Promise<ControlReply>, confirmText?: string) => {
    if (confirmText && !confirm(confirmText)) return;
    setError(null);
    try {
      const r = await call();
      if (r.job_id === null) {
        setJob({ id: 0, state: "succeeded", action, value: 0, previous: 0, reason: r.reason ?? "", user: "" });
      } else {
        setJob(await api.job(r.job_id));
      }
    } catch (err) {
      setError(message(err));
    }
  };

  // Mode A: the controller's programme returns after a timed change; Mode B: the unit's schedule.
  const timed = (parameter: "power" | "mode") => unit.controller_schedule || c?.sources[parameter] !== "manual";
  const p = controls.power;
  return (
    <section class="card form controls">
      <h2>Control</h2>

      <div>
        <h3>Power</h3>
        {p === null ? (
          <p class="muted small">Power is set by the unit's external inputs, not over the network.</p>
        ) : p.kind === "percent" ? (
          <>
            <label>
              {power === 0 ? "Off" : `${power} %`}
              <input
                type="range"
                min={0}
                max={p.max}
                step={1}
                value={power}
                disabled={running}
                onInput={(e) => {
                  const v = Number(e.currentTarget.value);
                  setPower(v > 0 && v < p.min ? p.min : v); // below the minimum means off or the minimum
                }}
              />
            </label>
            {(unit.controller_schedule || c?.sources.power !== "manual") && (
              <DurationPicker value={powerDuration} onChange={setPowerDuration} disabled={running} />
            )}
            <button
              type="button"
              disabled={running}
              onClick={() =>
                void send("power", () =>
                  api.setPower(unit.id, power, timed("power") ? powerDuration : 0),
                )
              }
            >
              Set power
            </button>
          </>
        ) : (
          <>
          {(unit.controller_schedule || c?.sources.power !== "manual") && (
            <DurationPicker value={powerDuration} onChange={setPowerDuration} disabled={running} />
          )}
          <div class="buttons">
            {LEVELS.slice(0, p.max + 1).map((label, level) => (
              <button
                type="button"
                key={label}
                disabled={running}
                class={c?.power === level ? "selected" : ""}
                onClick={() =>
                  void send("power", () =>
                    api.setPower(unit.id, level, timed("power") ? powerDuration : 0),
                  )
                }
              >
                {label}
              </button>
            ))}
          </div>
          </>
        )}
        {c && !unit.controller_schedule && <SourceLine unit={unit} parameter="power" running={running} send={send} />}
      </div>

      <div>
        <h3>Mode</h3>
        <label>
          Mode
          <select value={mode} disabled={running} onChange={(e) => setMode(e.currentTarget.value)}>
            {controls.modes.map((m) => (
              <option key={m} value={m}>
                {formatMode(m)}
              </option>
            ))}
          </select>
        </label>
        {(unit.controller_schedule || c?.sources.mode !== "manual") && (
          <DurationPicker value={modeDuration} onChange={setModeDuration} disabled={running} />
        )}
        <button
          type="button"
          disabled={running}
          onClick={() =>
            void send("mode", () => api.setMode(unit.id, mode, timed("mode") ? modeDuration : 0))
          }
        >
          Set mode
        </button>
        {c && !unit.controller_schedule && <SourceLine unit={unit} parameter="mode" running={running} send={send} />}
      </div>

      <div>
        <h3>Maintenance</h3>
        <div class="buttons">
          <button
            type="button"
            disabled={running}
            onClick={() =>
              void send(
                "filter-reset",
                () => api.resetFilter(unit.id),
                "Reset the filter-change interval? Do this after replacing the filters.",
              )
            }
          >
            Filters replaced
          </button>
          <button
            type="button"
            disabled={running}
            onClick={() =>
              void send("alarm-reset", () => api.resetAlarms(unit.id), "Acknowledge the unit's resettable alarms?")
            }
          >
            Reset alarms
          </button>
        </div>
      </div>

      {job && (
        <p class={job.state === "succeeded" ? "ok" : job.state === "running" ? "muted" : "error"} role="status">
          {describeJob(job)}
        </p>
      )}
      {error && (
        <p class="error" role="alert">
          {error}
        </p>
      )}
      <p class="muted small">
        {unit.controller_schedule ? (
          <>This controller runs the programme: a change lasts until the next switch point, or for the time you choose.</>
        ) : (
          <>
            With <strong>Schedule</strong>, a change lasts until the schedule's next step. <strong>Manual</strong> keeps
            it until you change it again.
          </>
        )}
      </p>
    </section>
  );
}

function DurationPicker({
  value,
  onChange,
  disabled,
}: {
  value: number;
  onChange: (minutes: number) => void;
  disabled: boolean;
}) {
  return (
    <label>
      How long
      <select value={value} disabled={disabled} onChange={(e) => onChange(Number(e.currentTarget.value))}>
        {DURATIONS.map((d) => (
          <option key={d.minutes} value={d.minutes}>
            {d.label}
          </option>
        ))}
      </select>
    </label>
  );
}

/** Which choice of the Schedule | Manual switch is lit, and the line under it. */
export function sourceChoice(source: ControlSource): { selected: "schedule" | "manual"; note: string } {
  switch (source) {
    case "manual":
      return { selected: "manual", note: "Kept until you change it." };
    case "temporary":
      return {
        selected: "schedule",
        note: "Temporary change: the schedule takes over at its next step. Tap Schedule to return now.",
      };
    case "schedule":
      return { selected: "schedule", note: "Follows the unit's weekly schedule." };
  }
}

function SourceLine({
  unit,
  parameter,
  running,
  send,
}: {
  unit: Unit;
  parameter: "power" | "mode";
  running: boolean;
  send: (action: string, call: () => Promise<ControlReply>) => Promise<void>;
}) {
  const source = unit.control?.sources[parameter] ?? "manual";
  const { selected, note } = sourceChoice(source);
  const choose = (target: "schedule" | "manual") =>
    void send("control-source", () => api.setSource(unit.id, parameter, target));
  // A lit choice is already in effect, except Schedule during a temporary change: tapping it
  // ends the override.
  const inEffect = (target: "schedule" | "manual") => target === source;
  return (
    <div class="source">
      <div class="segmented" role="group" aria-label={`${parameter === "power" ? "Power" : "Mode"} controlled by`}>
        {(["schedule", "manual"] as const).map((target) => (
          <button
            type="button"
            key={target}
            aria-pressed={selected === target}
            class={selected === target ? "on" : ""}
            disabled={running || inEffect(target)}
            onClick={() => choose(target)}
          >
            {target === "schedule" ? "Schedule" : "Manual"}
          </button>
        ))}
      </div>
      <p class="muted small">{note}</p>
    </div>
  );
}
