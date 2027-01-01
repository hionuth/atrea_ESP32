// SPDX-License-Identifier: Apache-2.0
//
// No @preact/preset-vite: it pulls a vulnerable prerender toolchain we don't use.
// Preact's JSX runtime is selected through tsconfig.json (jsxImportSource: "preact").
import { defineConfig } from "vitest/config";

export default defineConfig({
  build: {
    target: "es2020",
    sourcemap: false,
    assetsInlineLimit: 0, // no data: URIs (kept simple for the device CSP)
    modulePreload: { polyfill: false }, // the polyfill is an inline script, which the CSP blocks
  },
  server: {
    // `npm run dev` against a real device: ATREA_DEVICE=https://192.168.x.y npm run dev
    proxy: process.env.ATREA_DEVICE
      ? {
          "/api": { target: process.env.ATREA_DEVICE, secure: false, ws: true, changeOrigin: true },
        }
      : undefined,
  },
  test: {
    include: ["src/**/*.test.{ts,tsx}"],
  },
});
