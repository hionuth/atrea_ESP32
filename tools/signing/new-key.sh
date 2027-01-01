#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
#
# Creates the firmware signing key (ADR-0012), once per installation:
#   - private key: ~/.atrea/ota-signing-key.pem (outside the repository; back it up)
#   - public key:  firmware/keys/verification_key.bin (git-ignored; built into the firmware)
# With the key already there, it only (re)writes the public key. Never prints the private key.
set -euo pipefail

repo="$(cd "$(dirname "$0")/../.." && pwd)"
key_dir="${ATREA_KEY_DIR:-$HOME/.atrea}"
key="$key_dir/ota-signing-key.pem"
image="espressif/idf:v5.5.7"

mkdir -p "$key_dir" "$repo/firmware/keys"
chmod 700 "$key_dir"
if [[ -e "$key" ]]; then
  echo "Signing key exists: $key (kept)"
else
  docker run --rm -v "$key_dir":/keys "$image" bash -c \
    'espsecure.py generate_signing_key --version 1 /keys/ota-signing-key.pem >/dev/null'
  chmod 600 "$key"
  echo "Created the signing key: $key"
  echo "Back it up (e.g. in your password manager). Without it, updates need a USB cable."
fi
docker run --rm -v "$key_dir":/keys:ro -v "$repo/firmware/keys":/out "$image" bash -c \
  'espsecure.py extract_public_key --version 1 --keyfile /keys/ota-signing-key.pem /out/verification_key.bin >/dev/null'
echo "Public key for the firmware build: firmware/keys/verification_key.bin"
