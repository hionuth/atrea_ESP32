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

A device without Wi-Fi settings or accounts starts in **setup mode** (see
[06](06-web-api-and-ui.md#first-time-setup)). To test it, build without the Wi-Fi and admin
entries, for example with a `sdkconfig.setuptest` that only sets the poll spacing, and erase NVS
(`esptool erase-region 0x9000 0x6000`).

For quick development you can skip setup: a first admin account can also come from
`sdkconfig.local`. It is used once, on a device without accounts, and only its hash is stored:

```
CONFIG_ATREA_ADMIN_USERNAME="admin"
CONFIG_ATREA_ADMIN_PASSWORD="at least 12 characters"
```

Trying the API from the Mac (`-k` because the certificate is self-signed):

```bash
curl -k -c /tmp/atrea.jar -H 'X-Requested-With: atrea-ui' -H 'Content-Type: application/json' \
  -d '{"username":"admin","password":"…"}' https://atrea.local/api/auth/login
curl -k -b /tmp/atrea.jar https://atrea.local/api/units
```

To run the firmware against the simulator instead of the real units, start
`rd5-sim --host 0.0.0.0 --min-batch-interval 0.2` on your Mac, set both unit hosts to the Mac's IP
and ports 5020/5021, and set `CONFIG_ATREA_POLL_SPACING_MS=200`.

### Flashing without a native ESP-IDF install

Build in the container **into a container-local directory** (building through the macOS shared
folder can truncate object files), copy the images out, then flash with `esptool` from a venv:

```bash
cd firmware
docker run --rm -v "$PWD":/project -w /project espressif/idf:v5.5.7 bash -c '
  idf.py -B /tmp/b -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.local" set-target esp32 build &&
  mkdir -p build/bootloader build/partition_table &&
  cp /tmp/b/atrea_controller.bin /tmp/b/ota_data_initial.bin build/ &&
  cp /tmp/b/bootloader/bootloader.bin build/bootloader/ &&
  cp /tmp/b/partition_table/partition-table.bin build/partition_table/'

python3 -m venv ~/.venvs/esptool && ~/.venvs/esptool/bin/pip install esptool
cd build && ~/.venvs/esptool/bin/esptool --chip esp32 --port /dev/cu.usbserial-XXXX --baud 115200 \
  write-flash 0x1000 bootloader/bootloader.bin 0x8000 partition_table/partition-table.bin \
  0xf000 ota_data_initial.bin 0x20000 atrea_controller.bin
```

Notes from the first bring-up:

- Use **115200 baud**. 921600 failed on this ATOM Lite's USB-serial chip.
- **Opening the serial port resets the ATOM Lite** (auto-reset circuit). Each reset leaves a
  half-open Modbus connection on the unit or simulator (Q16). Restart the simulator, or wait for
  its idle timeout, before judging reconnect behaviour.
- Back up the original flash first:
  `esptool --port … --baud 115200 read-flash 0 0x400000 original-flash-backup.bin`.
  To restore: `esptool --port … --baud 115200 write-flash 0 original-flash-backup.bin`.

### Signing key and over-the-air updates

Updates from the web app must be signed ([ADR-0012](adr/0012-signed-ota-without-secure-boot.md)).
Once per installation, create the key:

```bash
tools/signing/new-key.sh
```

It writes the private key to `~/.atrea/ota-signing-key.pem` (readable only by you; **back it
up**, for example in your password manager) and the public key to
`firmware/keys/verification_key.bin`, which every firmware build needs (git-ignored). Running it
again keeps the existing key and only rewrites the public key, for example on a new clone.

Flashing over USB needs no signature. For an update over Wi-Fi, build as above, then sign:

```bash
tools/signing/sign.sh firmware/build/atrea_controller.bin
# -> firmware/build/atrea_controller-signed.bin
```

In the app: **Settings → Firmware**, choose the `-signed.bin` file, **Install**. The controller
checks the header first (project, version not older unless "allow an older version" is ticked),
writes the image to the spare slot, checks the signature, and restarts into it (about 15 s for
the upload). The new firmware keeps itself after 60 s of healthy running; otherwise it returns to
the previous version within 5 minutes. Versions come from `firmware/version.txt`.

To test the rollback, build an image with `CONFIG_ATREA_OTA_SELFTEST_FAIL=y` and a higher
version, sign and install it: it runs for 5 minutes, then the previous firmware comes back.

### Trusted certificate

`tools/local-ca` gives the controller a certificate from your own CA, so browsers stop warning
([ADR-0013](adr/0013-local-ca-for-the-https-certificate.md)); the steps are in the
[user guide](user-guide.md#trust-the-controllers-certificate). Its tests run in the Python tools CI
job like the other tools.

For `idf.py flash monitor` instead, install ESP-IDF v5.5.7 natively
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
npm run lint && npm run typecheck && npm test && npm run build && npm run size
node scripts/embed.mjs   # embed dist/ into the firmware (then rebuild the firmware)

# Develop against a real device (API and WebSocket proxied; sign in as usual):
ATREA_DEVICE=https://192.0.2.20 npm run dev
```

Without `embed.mjs` the firmware embeds a placeholder page instead of the app.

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
