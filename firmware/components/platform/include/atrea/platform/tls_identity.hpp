// SPDX-License-Identifier: Apache-2.0
//
// The controller's HTTPS identity (ADR-0013): an ECDSA P-256 key generated on the device and a
// certificate, self-signed at first, or issued by the owner's local CA (tools/local-ca). The key
// never leaves the device; only certificate requests and certificates cross the network.
#pragma once

#include <array>
#include <cstddef>
#include <string_view>

#include "atrea/crypto/x509.hpp"

namespace atrea::platform {

inline constexpr const char* kTlsHost = "atrea.local";

struct TlsIdentity {
  std::array<char, crypto::kMaxCertPem> certPem{};
  std::array<char, 320> keyPem{};
  std::array<char, 100> fingerprint{};  // SHA-256 of the DER certificate, "AB:CD:..." (95 chars)
};

/// Loads the identity from NVS, or generates and stores a new one. Returns false on failure.
bool loadOrCreateTlsIdentity(TlsIdentity& out);

/// Checks a certificate against the device key and stores it; it is used after the next restart.
[[nodiscard]] crypto::CertProblem installCertificate(const TlsIdentity& id, std::string_view pem);

/// Replaces the stored certificate with a new self-signed one for the same key.
[[nodiscard]] bool restoreSelfSignedCertificate(const TlsIdentity& id);

}  // namespace atrea::platform
