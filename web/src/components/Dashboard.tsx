// SPDX-License-Identifier: Apache-2.0
import type { Unit } from "../types";
import { UnitCard } from "./UnitCard";

export function Dashboard({ units }: { units: Unit[] | null }) {
  if (units === null) {
    return <p class="muted center">Loading…</p>;
  }
  return (
    <div class="grid">
      {units
        .filter((u) => u.enabled)
        .map((u) => (
          <UnitCard key={u.id} unit={u} />
        ))}
    </div>
  );
}
