#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
#
# Signs a firmware image for an over-the-air update (ADR-0012):
#   tools/signing/sign.sh firmware/build/atrea_controller.bin [output.bin]
# The output defaults to <input>-signed.bin. The private key stays in ~/.atrea and is mounted
# read-only into the ESP-IDF container; it is never copied or printed.
set -euo pipefail

in="${1:?usage: sign.sh <image.bin> [output.bin]}"
out="${2:-${in%.bin}-signed.bin}"
key_dir="${ATREA_KEY_DIR:-$HOME/.atrea}"
image="espressif/idf:v5.5.7"

[[ -f "$key_dir/ota-signing-key.pem" ]] || { echo "No signing key; run tools/signing/new-key.sh" >&2; exit 1; }
in_dir="$(cd "$(dirname "$in")" && pwd)"
out_dir="$(mkdir -p "$(dirname "$out")" && cd "$(dirname "$out")" && pwd)"
docker run --rm -v "$key_dir":/keys:ro -v "$in_dir":/in:ro -v "$out_dir":/out "$image" bash -c \
  "espsecure.py sign_data --version 1 --keyfile /keys/ota-signing-key.pem \
     --output '/out/$(basename "$out")' '/in/$(basename "$in")' >/dev/null &&
   espsecure.py verify_signature --version 1 --keyfile /keys/ota-signing-key.pem \
     '/out/$(basename "$out")' | tail -1"
echo "Signed image: $out"
