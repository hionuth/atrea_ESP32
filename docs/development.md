# Development guide

Every check CI runs can also run locally. Docker is the only hard requirement, because the
toolchains run in the same pinned containers CI uses.

## Repository layout

| Path | Content |
|------|---------|
| `firmware/` | ESP-IDF project (`main/`, `components/core/`, `test/host/`) |
| `web/` | PWA source (TypeScript, Preact, Vite) |
| `tools/rd5-probe/` | Read-only Modbus probe for the real units |
| `.github/` | Workflows and Dependabot |
| `.semgrep/` | Project-specific SAST rules |

## Firmware

```bash
# Build (pinned ESP-IDF v5.5.7 container)
docker run --rm -v "$PWD":/project -w /project/firmware \
  espressif/idf:v5.5.7 idf.py set-target esp32 build
```

Development values (Wi-Fi and unit addresses) go in `firmware/sdkconfig.local`, which is
git-ignored. Until the setup access point exists, this is how a dev build gets onto your network:

```
CONFIG_ATREA_WIFI_SSID="your-ssid"
CONFIG_ATREA_WIFI_PASSWORD="your-password"
CONFIG_ATREA_UNIT1_HOST="192.0.2.10"
CONFIG_ATREA_UNIT2_HOST="192.0.2.11"
```

```bash
idf.py -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.local" build
```

To run the firmware against the simulator instead of the real units, start
`rd5-sim --host 0.0.0.0 --min-batch-interval 0.2` on your Mac, set both unit hosts to the Mac's IP
and ports 5020/5021, and set `CONFIG_ATREA_POLL_SPACING_MS=200`.

Flashing needs USB access to the ATOM Lite, which Docker on macOS doesn't pass through. For
flashing, install ESP-IDF v5.5.7 natively
([Espressif guide](https://docs.espressif.com/projects/esp-idf/en/v5.5.7/esp32/get-started/)), then:

```bash
cd firmware && idf.py -p /dev/cu.usbserial-XXXX flash monitor
```

## Host tests (portable core)

```bash
cmake -S firmware/test/host -B build/host -G Ninja      # ASan + UBSan on by default
cmake --build build/host && ctest --test-dir build/host --output-on-failure
```

End-to-end against the simulator (the same step CI runs):

```bash
(cd tools/rd5-sim && python3 -m rd5_sim --unit ecv380 --port 5021 --strict-timing \
   --min-batch-interval 0.2 --extra-connection replace &)
ATREA_SIM_PORT=5021 ATREA_SIM_SPACING_MS=200 ctest --test-dir build/host -R SimIntegration
```

Coverage: configure with `-DATREA_SANITIZE=OFF -DATREA_COVERAGE=ON`, then
`gcovr -r . --filter firmware/components/core/ build/cov`.

## Web

```bash
cd web
npm ci
npm run dev          # local dev server
npm run lint && npm run typecheck && npm test && npm run build && npm run size
```

## rd5-sim and rd5-probe

Run the two simulated units locally and point anything Modbus at them:

```bash
cd tools/rd5-sim && python3 -m rd5_sim      # ecv280 on 127.0.0.1:5020, ecv380 on :5021
```

See [tools/rd5-sim/README.md](../tools/rd5-sim/README.md) and
[tools/rd5-probe/README.md](../tools/rd5-probe/README.md).

## Security checks

```bash
# Secrets
docker run --rm -v "$PWD":/repo zricethezav/gitleaks:v8.30.1 git /repo --redact
# SAST
docker run --rm -v "$PWD":/src -w /src semgrep/semgrep:1.190.0 semgrep scan --error --metrics=off \
  --config p/c --config p/javascript --config p/typescript --config p/python \
  --config p/github-actions --config p/secrets --config .semgrep/
# Dependencies
docker run --rm -v "$PWD":/src -w /src ghcr.io/google/osv-scanner-action:v2.8.1 --recursive ./
# Workflows
docker run --rm -v "$PWD":/repo -w /repo rhysd/actionlint:1.7.12
```

## Pre-commit hooks

```bash
pipx install pre-commit && pre-commit install
```

This runs formatting, ruff and gitleaks before every commit.
