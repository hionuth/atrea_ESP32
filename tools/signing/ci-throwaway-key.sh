#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
#
# CI only (inside the ESP-IDF container, after export.sh): gives the build a public key whose
# private half is deleted at once. CI images therefore accept no over-the-air update; release
# images are built and signed locally (ADR-0012).
set -euo pipefail
repo="$(cd "$(dirname "$0")/../.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$repo/firmware/keys"
espsecure.py generate_signing_key --version 1 "$tmp/key.pem" >/dev/null
espsecure.py extract_public_key --version 1 --keyfile "$tmp/key.pem" \
  "$repo/firmware/keys/verification_key.bin" >/dev/null
echo "Throwaway verification key written; its private key is discarded"
