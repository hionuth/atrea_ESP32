// SPDX-License-Identifier: Apache-2.0
import type { ComponentChildren } from "preact";

import {
  formatAge,
  formatMode,
  formatSeason,
  formatSource,
  formatTemperature,
  formatVolts,
  formatZone,
  statusLabel,
  unitStatus,
} from "../format";
import type { Me, Unit } from "../types";
import { Controls } from "./Controls";
import { ScheduleCard } from "./ScheduleCard";

function Row({ label, children }: { label: string; children: ComponentChildren }) {
  return (
    <div class="row">
      <dt>{label}</dt>
      <dd>{children}</dd>
    </div>
  );
}

export function UnitDetail({ unit, me }: { unit: Unit | undefined; me?: Me }) {
  if (!unit) {
    return (
      <p class="center">
        Unit not found. <a href="#/">Back</a>
      </p>
    );
  }
  const c = unit.control;
  const s = unit.sensors;
  const flow = unit.airflow;
  const hasFlow = flow.supply_requested + flow.extract_requested + flow.supply_actual + flow.extract_actual > 0;
  return (
    <div class="detail">
      <a class="back" href="#/">
        ‹ All units
      </a>
      <div class="card-head">
        <h1>{unit.name}</h1>
        <span class={`badge status-${unitStatus(unit)}`}>
          <span class="dot" aria-hidden="true" />
          {statusLabel(unit)}
        </span>
      </div>
      <p class="muted small">
        {formatSeason(unit.season)} · updated {formatAge(unit.age_s)}
      </p>

      {unit.alarms.length > 0 && (
        <section class="card">
          <h2>Alarms and warnings</h2>
          <ul class="alarms">
            {unit.alarms.map((a) => (
              <li key={a.id} class={`alarm-${a.severity}`}>
                <strong>{a.severity === "alarm" ? "Alarm" : "Warning"}</strong> {a.description}{" "}
                <span class="muted small">{a.id}</span>
              </li>
            ))}
          </ul>
        </section>
      )}

      <section class="card">
        <h2>Operation</h2>
        {c ? (
          <dl class="rows">
            <Row label="Power">
              {c.power}% <span class="muted">({formatSource(c.sources.power)})</span>
            </Row>
            <Row label="Mode">
              {formatMode(c.mode)} <span class="muted">({formatSource(c.sources.mode)})</span>
            </Row>
            <Row label="Requested temperature">
              {formatTemperature(c.temperature)} <span class="muted">({formatSource(c.sources.temperature)})</span>
            </Row>
            <Row label="Zone">
              {formatZone(c.zone)} <span class="muted">({formatSource(c.sources.zone)})</span>
            </Row>
          </dl>
        ) : (
          <p class="muted">No data yet.</p>
        )}
      </section>

      <ScheduleCard unit={unit} />

      {me?.role === "admin" && <Controls unit={unit} />}

      <section class="card">
        <h2>Temperatures</h2>
        <dl class="rows">
          <Row label="Outdoor air (ODA)">{formatTemperature(s.outdoor)}</Row>
          <Row label="Supply air (SUP)">{formatTemperature(s.supply)}</Row>
          <Row label="Extract air (ETA)">{formatTemperature(s.extract)}</Row>
          <Row label="Exhaust air (EHA)">{formatTemperature(s.exhaust)}</Row>
          <Row label="Indoor (IDA)">{formatTemperature(s.indoor)}</Row>
          <Row label="Outdoor average">{formatTemperature(s.outdoor_average)}</Row>
        </dl>
      </section>

      {hasFlow && (
        <section class="card">
          <h2>Airflow</h2>
          <dl class="rows">
            <Row label="Supply">
              {flow.supply_actual} m³/h <span class="muted">(requested {flow.supply_requested})</span>
            </Row>
            <Row label="Extract">
              {flow.extract_actual} m³/h <span class="muted">(requested {flow.extract_requested})</span>
            </Row>
          </dl>
        </section>
      )}

      <section class="card">
        <h2>Unit</h2>
        <dl class="rows">
          <Row label="Fan outputs">
            {formatVolts(unit.outputs.m1_mv)} / {formatVolts(unit.outputs.m2_mv)}
          </Row>
          <Row label="Heating">{unit.outputs.heating ? "Active" : "Off"}</Row>
          <Row label="Fan control">{unit.config.fan_control ?? "—"}</Row>
          <Row label="Bypass">{unit.config.bypass_fitted ? "Fitted" : "Not fitted"}</Row>
          <Row label="Filter change period">{unit.config.filter_period_days} days</Row>
          <Row label="Unit clock">{unit.clock?.replace("T", " ") ?? "—"}</Row>
        </dl>
      </section>
    </div>
  );
}
