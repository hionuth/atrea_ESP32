// SPDX-License-Identifier: Apache-2.0
//
// The device's TLS identity: an ECDSA P-256 key and a self-signed certificate for atrea.local,
// generated on the device at first boot and kept in NVS (docs/07-security.md).
#pragma once

#include <array>
#include <cstddef>

namespace atrea::platform {

struct TlsIdentity {
  std::array<char, 1024> certPem{};
  std::array<char, 320> keyPem{};
  std::array<char, 100> fingerprint{};  // SHA-256 of the DER certificate, "AB:CD:..." (95 chars)
};

/// Loads the identity from NVS, or generates and stores a new one. Returns false on failure.
bool loadOrCreateTlsIdentity(TlsIdentity& out);

}  // namespace atrea::platform
