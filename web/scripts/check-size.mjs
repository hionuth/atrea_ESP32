// SPDX-License-Identifier: Apache-2.0
// Fails when the gzipped web bundle exceeds the budget in docs/06-web-api-and-ui.md.
import { readdirSync, readFileSync, statSync } from "node:fs";
import { join } from "node:path";
import { gzipSync } from "node:zlib";

const BUDGET_BYTES = 150 * 1024;
const dist = new URL("../dist/", import.meta.url).pathname;

function files(dir) {
  return readdirSync(dir).flatMap((name) => {
    const path = join(dir, name);
    return statSync(path).isDirectory() ? files(path) : [path];
  });
}

let total = 0;
for (const file of files(dist)) {
  const size = gzipSync(readFileSync(file), { level: 9 }).length;
  total += size;
  console.log(`${String(size).padStart(8)}  ${file.slice(dist.length)}`);
}
console.log(`${String(total).padStart(8)}  total gzipped (budget ${BUDGET_BYTES})`);
if (total > BUDGET_BYTES) {
  console.error("Web bundle exceeds the size budget.");
  process.exit(1);
}
