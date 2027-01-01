// SPDX-License-Identifier: Apache-2.0
import { formatTemperature } from "./format";

/** M0 placeholder. Real screens arrive in M2 (see docs/06-web-api-and-ui.md). */
export function App() {
  return (
    <main>
      <h1>Atrea</h1>
      <p>Controller UI skeleton. Sample reading: {formatTemperature(14.3)}</p>
    </main>
  );
}
