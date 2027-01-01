// SPDX-License-Identifier: Apache-2.0
import { formatAge, formatMode, formatSource, formatTemperature, statusLabel, unitStatus } from "../format";
import type { Unit } from "../types";

export function UnitCard({ unit }: { unit: Unit }) {
  const status = unitStatus(unit);
  const c = unit.control;
  return (
    <a class={`card unit-card status-${status}`} href={`#/unit/${unit.id}`}>
      <div class="card-head">
        <h2>{unit.name}</h2>
        <span class={`badge status-${status}`}>
          <span class="dot" aria-hidden="true" />
          {statusLabel(unit)}
        </span>
      </div>
      {c ? (
        <div class="headline">
          <span class="big">{c.power}%</span>
          <span>
            {formatMode(c.mode)}
            <br />
            <span class="muted">{formatSource(c.sources.power)}</span>
          </span>
        </div>
      ) : (
        <p class="muted headline">No data yet</p>
      )}
      <dl class="temps">
        <div>
          <dt>Outdoor</dt>
          <dd>{formatTemperature(unit.sensors.outdoor)}</dd>
        </div>
        <div>
          <dt>Supply</dt>
          <dd>{formatTemperature(unit.sensors.supply)}</dd>
        </div>
        <div>
          <dt>Indoor</dt>
          <dd>{formatTemperature(unit.sensors.indoor)}</dd>
        </div>
      </dl>
      <p class="muted small">
        {unit.alarms.length > 0
          ? `${unit.alarms.length} alarm${unit.alarms.length > 1 ? "s" : ""}/warning${unit.alarms.length > 1 ? "s" : ""} · `
          : ""}
        Updated {formatAge(unit.age_s)}
      </p>
    </a>
  );
}
