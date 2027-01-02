// SPDX-License-Identifier: Apache-2.0
//
// Certificate handling for the controller's HTTPS identity (ADR-0013): a certificate request
// for the device's own key, and the checks a certificate from the local CA must pass before the
// device uses it. The private key never leaves the device.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace atrea::crypto {

inline constexpr std::size_t kMaxCertPem = 2048;

/// Writes a PEM certificate signing request for `keyPem` (PEM private key), with subject
/// CN=`host` and subjectAltNames DNS:`host` and, when non-zero, IP:`ipv4` (host byte order:
/// 10.0.0.2 = 0x0A000002). Returns the PEM length, or 0 on failure.
std::size_t writeCsr(const char* keyPem, std::string_view host, uint32_t ipv4, char* out,
                     std::size_t capacity);

enum class CertProblem : uint8_t {
  kNone,
  kUnreadable,    // not a PEM certificate
  kKeyMismatch,   // issued for another key
  kWrongName,     // no subjectAltName DNS entry for the controller's host name
  kIsCa,          // a CA certificate, not a server certificate
  kNotForServer,  // extended key usage present but without serverAuth
  kTooLarge,
};

[[nodiscard]] const char* toString(CertProblem problem);

struct CertInfo {
  std::array<char, 64> subject{};  // "CN=atrea.local, O=..."
  std::array<char, 96> issuer{};
  std::array<char, 20> notBefore{};  // "2027-01-02 10:00:00" (UTC)
  std::array<char, 20> notAfter{};
  std::array<char, 96> names{};  // subjectAltNames, "atrea.local, 10.0.0.2"
  bool selfSigned = false;
  std::array<char, 100> fingerprint{};  // SHA-256 of the DER, "AB:CD:..."
};

/// Reads a certificate's details (for the settings page). False if it can't be parsed.
bool describeCertificate(const char* certPem, CertInfo& info);

/// Checks that `certPem` can serve HTTPS for `host` with the device's key `keyPem`: readable,
/// same public key, DNS name present, not a CA, serverAuth if EKU is present, size within
/// kMaxCertPem. The issuer is not checked: the phones decide whom they trust.
[[nodiscard]] CertProblem checkServerCertificate(std::string_view certPem, const char* keyPem,
                                                 std::string_view host);

/// Writes a new self-signed certificate for `keyPem` (used at first boot and to go back to it).
/// Returns the PEM length, or 0 on failure.
std::size_t writeSelfSigned(const char* keyPem, std::string_view host, char* out,
                            std::size_t capacity);

/// Generates a new ECDSA P-256 private key as PEM. Returns the length, or 0 on failure.
std::size_t generateKey(char* out, std::size_t capacity);

}  // namespace atrea::crypto
