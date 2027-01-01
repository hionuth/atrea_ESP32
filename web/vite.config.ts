// SPDX-License-Identifier: Apache-2.0
//
// No @preact/preset-vite: it pulls a vulnerable prerender toolchain we don't use.
// Preact's JSX runtime is selected through tsconfig.json (jsxImportSource: "preact").
import { defineConfig } from "vitest/config";

export default defineConfig({
  build: {
    target: "es2020",
    sourcemap: false,
    assetsInlineLimit: 0,
  },
  test: {
    include: ["src/**/*.test.ts"],
  },
});
