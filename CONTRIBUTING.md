# Contributing

## Workflow

1. Branch from `main`: `m<N>/<topic>` for milestone work (e.g. `m2/modbus-client`), or
   `fix/<topic>`, `docs/<topic>`.
2. Keep each pull request focused. All CI checks must pass before merging
   ([docs/08-ci-and-quality.md](docs/08-ci-and-quality.md)).
3. Update the docs and add an ADR when a change affects design or behaviour
   ([docs/adr/README.md](docs/adr/README.md)).
4. Squash-merge into `main`.

## Rules that matter here

- **Unit safety:** every Modbus write goes through `WritePolicy` and its allow-list
  ([ADR-0006](docs/adr/0006-write-allow-list.md)). CI has a Semgrep rule for this.
- **Public repository:** never commit Wi-Fi credentials, unit passwords, LAN IP addresses, serial
  numbers, HAR captures or signing keys ([ADR-0009](docs/adr/0009-license-and-visibility.md)).
- **Licensing:** new source files start with `SPDX-License-Identifier: Apache-2.0`.

## Local setup

See [docs/development.md](docs/development.md).

## Commit messages

Use a short imperative subject with a type prefix: `feat:`, `fix:`, `docs:`, `ci:`, `test:`, `chore:`.
