// SPDX-License-Identifier: Apache-2.0
// Mode A weekly programmes (M6): status for everyone, the week editor for admins.
import { useEffect, useState } from "preact/hooks";

import { api, ApiError } from "../api";
import { formatMode, formatRemaining } from "../format";
import { copyDay, DAYS, MAX_POINTS, MODE_NAMES, normalized, validateSchedule } from "../schedule-edit";
import type { Me, PointStatus, ScheduleConfig, Unit, UnitScheduleStatus, WeekProgram } from "../types";

type Season = "heating" | "non-heating";
const SEASON_LABEL: Record<Season, string> = { heating: "Heating season", "non-heating": "Non-heating season" };

function message(err: unknown): string {
  return err instanceof ApiError ? err.message : "The controller did not answer.";
}

const clone = <T,>(v: T): T => JSON.parse(JSON.stringify(v)) as T;

export function describePoint(p: PointStatus): string {
  return `${DAYS[p.weekday]} ${p.time}: ${p.power} %, ${formatMode(MODE_NAMES[p.mode] ?? "")}`;
}

export function describeStatus(s: UnitScheduleStatus | undefined, controllerMode: boolean): string {
  if (!controllerMode) return "The unit runs its own programme (Settings → Schedule).";
  if (!s || (!s.running && !s.waiting)) return "This unit's programme is off.";
  if (!s.running) return `Waiting: ${s.waiting}.`;
  const parts = [`Now ${s.active ? describePoint(s.active) : "—"}`];
  if (s.override === "external") parts.push("changed on the unit: kept until the next switch point");
  if (s.override === "app")
    parts.push(s.override_s > 0 ? `changed in the app: programme back ${formatRemaining(s.override_s)}` : "changed in the app: kept until the next switch point");
  if (s.next) parts.push(`next ${describePoint(s.next)}`);
  return parts.join(" · ");
}

export function SchedulePage({ me, units, controllerMode }: { me: Me; units: Unit[] | null; controllerMode: boolean }) {
  const admin = me.role === "admin";
  const [config, setConfig] = useState<ScheduleConfig | null>(null);
  const [unitIndex, setUnitIndex] = useState(0);
  const [season, setSeason] = useState<Season>("heating");
  const [error, setError] = useState<string | null>(null);
  const [ok, setOk] = useState<string | null>(null);
  const [busy, setBusy] = useState(false);

  useEffect(() => {
    api.schedule().then(setConfig, (err: unknown) => setError(message(err)));
  }, []);

  if (!config) {
    return (
      <div class="detail settings">
        <h1>Schedule</h1>
        {error ? <p class="error">{error}</p> : <p class="muted">Loading…</p>}
      </div>
    );
  }

  const unit = config.units[unitIndex];
  const week: WeekProgram = unit ? unit.programs[season] : [];
  const update = (change: (c: ScheduleConfig) => void) => {
    const next = clone(config);
    change(next);
    setConfig(next);
    setOk(null);
  };
  const setWeek = (w: WeekProgram) =>
    update((c) => {
      const u = c.units[unitIndex];
      if (u) u.programs[season] = w;
    });

  const save = async () => {
    const problem = validateSchedule(config);
    setError(problem);
    if (problem) return;
    setBusy(true);
    try {
      setConfig(await api.saveSchedule(normalized(config)));
      setOk("Saved. The controller applies the current switch point now.");
    } catch (err) {
      setError(message(err));
    } finally {
      setBusy(false);
    }
  };

  const unitName = (i: number) => units?.[i]?.name ?? `Unit ${i + 1}`;
  return (
    <div class="detail settings schedule-page">
      <a class="back" href="#/">
        ← All units
      </a>
      <h1>Schedule</h1>
      {!controllerMode && (
        <p class="notice">
          The units run their own programmes now; these programmes are used when this controller runs the schedule
          (Settings → Schedule).
        </p>
      )}

      <section class="card">
        <h2>Now</h2>
        <dl class="rows">
          {config.units.map((u, i) => (
            <div class="row" key={i}>
              <dt>{unitName(i)}</dt>
              <dd>{describeStatus(u.status, controllerMode && u.enabled)}</dd>
            </div>
          ))}
        </dl>
      </section>

      <section class="card form">
        <h2>Season</h2>
        <label>
          Which programme applies
          <select
            value={config.season_source}
            disabled={!admin}
            onChange={(e) => update((c) => (c.season_source = e.currentTarget.value as ScheduleConfig["season_source"]))}
          >
            <option value="unit">The unit's own season (it can switch by outdoor temperature)</option>
            <option value="manual">Chosen here</option>
            <option value="dates">By date</option>
          </select>
        </label>
        {config.season_source === "manual" && (
          <div class="segmented" role="group" aria-label="Season">
            {(["heating", "non-heating"] as const).map((s) => (
              <button
                type="button"
                key={s}
                aria-pressed={config.manual_season === s}
                class={config.manual_season === s ? "on" : ""}
                disabled={!admin}
                onClick={() => update((c) => (c.manual_season = s))}
              >
                {s === "heating" ? "Heating" : "Non-heating"}
              </button>
            ))}
          </div>
        )}
        {config.season_source === "dates" && (
          <div class="unit-fields">
            <label>
              Heating from (MM-DD)
              <input value={config.heating_from} disabled={!admin} onInput={(e) => update((c) => (c.heating_from = e.currentTarget.value))} />
            </label>
            <label>
              to
              <input value={config.heating_to} disabled={!admin} onInput={(e) => update((c) => (c.heating_to = e.currentTarget.value))} />
            </label>
          </div>
        )}
      </section>

      <section class="card form">
        <div class="segmented" role="group" aria-label="Unit">
          {config.units.map((_, i) => (
            <button type="button" key={i} aria-pressed={unitIndex === i} class={unitIndex === i ? "on" : ""} onClick={() => setUnitIndex(i)}>
              {unitName(i)}
            </button>
          ))}
        </div>
        {unit && (
          <label class="check">
            <input
              type="checkbox"
              checked={unit.enabled}
              disabled={!admin}
              onChange={(e) => {
                const on = e.currentTarget.checked;
                update((c) => {
                  const u = c.units[unitIndex];
                  if (u) u.enabled = on;
                });
              }}
            />
            Run this unit's programme (when this controller runs the schedule)
          </label>
        )}
        <div class="segmented" role="group" aria-label="Season">
          {(["heating", "non-heating"] as const).map((s) => (
            <button type="button" key={s} aria-pressed={season === s} class={season === s ? "on" : ""} onClick={() => setSeason(s)}>
              {SEASON_LABEL[s]}
            </button>
          ))}
        </div>

        {DAYS.map((dayName, d) => (
          <DayEditor
            key={dayName}
            name={dayName}
            points={week[d] ?? []}
            admin={admin}
            onChange={(points) => {
              const w = clone(week);
              w[d] = points;
              setWeek(w);
            }}
            onCopy={(to) => setWeek(copyDay(week, d, to))}
            day={d}
          />
        ))}

        {admin && (
          <div class="buttons">
            <button
              type="button"
              class="secondary"
              onClick={() =>
                update((c) => {
                  const u = c.units[unitIndex];
                  if (u) u.programs[season === "heating" ? "non-heating" : "heating"] = clone(week);
                })
              }
            >
              Copy to the {season === "heating" ? "non-heating" : "heating"} season
            </button>
            <button
              type="button"
              class="secondary"
              onClick={() =>
                update((c) => {
                  const from = c.units[unitIndex];
                  const to = c.units[unitIndex === 0 ? 1 : 0];
                  if (from && to) to.programs = clone(from.programs);
                })
              }
            >
              Copy both seasons to {unitName(unitIndex === 0 ? 1 : 0)}
            </button>
          </div>
        )}
        {error && (
          <p class="error" role="alert">
            {error}
          </p>
        )}
        {ok && (
          <p class="ok" role="status">
            {ok}
          </p>
        )}
        {admin && (
          <button type="button" disabled={busy} onClick={() => void save()}>
            {busy ? "Saving…" : "Save programmes"}
          </button>
        )}
        <p class="muted small">
          A switch point stays in force until the next one; a day without switch points continues the day before. A change
          made on the unit's panel lasts until the next switch point.
        </p>
      </section>
    </div>
  );
}

function DayEditor({
  name,
  day,
  points,
  admin,
  onChange,
  onCopy,
}: {
  name: string;
  day: number;
  points: [string, number, number][];
  admin: boolean;
  onChange: (points: [string, number, number][]) => void;
  onCopy: (to: number[]) => void;
}) {
  const set = (i: number, value: [string, number, number]) => onChange(points.map((p, j) => (j === i ? value : p)));
  return (
    <div class="day">
      <div class="card-head">
        <h3>{name}</h3>
        {admin && (
          <span>
            {day < 5 && (
              <button type="button" class="link" onClick={() => onCopy([0, 1, 2, 3, 4])}>
                Copy to weekdays
              </button>
            )}
            <button type="button" class="link" onClick={() => onCopy([0, 1, 2, 3, 4, 5, 6])}>
              Copy to all days
            </button>
          </span>
        )}
      </div>
      {points.length === 0 && <p class="muted small">No switch points: the day before continues.</p>}
      {points.map((p, i) => (
        <div class="point" key={i}>
          <input type="time" aria-label="Time" value={p[0]} disabled={!admin} onInput={(e) => set(i, [e.currentTarget.value, p[1], p[2]])} />
          <input
            type="number"
            aria-label="Power %"
            min={0}
            max={100}
            value={p[1]}
            disabled={!admin}
            onInput={(e) => set(i, [p[0], Number(e.currentTarget.value), p[2]])}
          />
          <select aria-label="Mode" value={p[2]} disabled={!admin} onChange={(e) => set(i, [p[0], p[1], Number(e.currentTarget.value)])}>
            {MODE_NAMES.map((m, n) => (
              <option key={m} value={n}>
                {formatMode(m)}
              </option>
            ))}
          </select>
          {admin && (
            <button type="button" class="link danger" aria-label="Remove" onClick={() => onChange(points.filter((_, j) => j !== i))}>
              ✕
            </button>
          )}
        </div>
      ))}
      {admin && points.length < MAX_POINTS && (
        <button
          type="button"
          class="link"
          onClick={() => onChange([...points, [points.length ? "12:00" : "06:00", points.at(-1)?.[1] ?? 40, points.at(-1)?.[2] ?? 2]])}
        >
          + Add switch point
        </button>
      )}
    </div>
  );
}
