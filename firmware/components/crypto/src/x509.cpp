// SPDX-License-Identifier: Apache-2.0
#include "atrea/crypto/x509.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>

#include "atrea/crypto/crypto.hpp"
#include "mbedtls/ecp.h"
#include "mbedtls/oid.h"
#include "mbedtls/pk.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/x509_csr.h"

namespace atrea::crypto {
namespace {

// mbedTLS RNG callback backed by the platform's random source (hardware RNG on the ESP32).
int rng(void* /*ctx*/, unsigned char* out, std::size_t size) {
  randomBytes(out, size);
  return 0;
}

class Key {
 public:
  Key() { mbedtls_pk_init(&pk_); }
  ~Key() { mbedtls_pk_free(&pk_); }
  Key(const Key&) = delete;
  Key& operator=(const Key&) = delete;
  Key(Key&&) = delete;
  Key& operator=(Key&&) = delete;

  bool parse(const char* pem) {
    return pem != nullptr &&
           mbedtls_pk_parse_key(&pk_, reinterpret_cast<const unsigned char*>(pem),  // NOLINT
                                std::strlen(pem) + 1, nullptr, 0, rng, nullptr) == 0;
  }
  mbedtls_pk_context* get() { return &pk_; }

 private:
  mbedtls_pk_context pk_{};
};

class Cert {
 public:
  Cert() { mbedtls_x509_crt_init(&crt_); }
  ~Cert() { mbedtls_x509_crt_free(&crt_); }
  Cert(const Cert&) = delete;
  Cert& operator=(const Cert&) = delete;
  Cert(Cert&&) = delete;
  Cert& operator=(Cert&&) = delete;

  // Parses exactly one PEM certificate (the first, if the text holds a chain).
  bool parse(std::string_view pem) {
    if (pem.empty() || pem.size() >= kMaxCertPem) {
      return false;
    }
    std::array<char, kMaxCertPem> copy{};  // mbedTLS wants a NUL-terminated PEM
    std::memcpy(copy.data(), pem.data(), pem.size());
    return mbedtls_x509_crt_parse(&crt_,
                                  reinterpret_cast<const unsigned char*>(copy.data()),  // NOLINT
                                  pem.size() + 1) == 0;
  }
  mbedtls_x509_crt* get() { return &crt_; }

 private:
  mbedtls_x509_crt crt_{};
};

// A subjectAltName list for a DNS name and, optionally, an IPv4 address. mbedTLS keeps SAN
// values in a union, so this interop code accesses union members.
// NOLINTBEGIN(cppcoreguidelines-pro-type-union-access)
struct Sans {
  Sans(std::string_view host, uint32_t ipv4) {
    dns.node.type = MBEDTLS_X509_SAN_DNS_NAME;
    dns.node.san.unstructured_name.p =
        reinterpret_cast<unsigned char*>(const_cast<char*>(host.data()));  // NOLINT: C API
    dns.node.san.unstructured_name.len = host.size();
    if (ipv4 != 0) {
      ipBytes = {static_cast<unsigned char>(ipv4 >> 24U), static_cast<unsigned char>(ipv4 >> 16U),
                 static_cast<unsigned char>(ipv4 >> 8U), static_cast<unsigned char>(ipv4)};
      ip.node.type = MBEDTLS_X509_SAN_IP_ADDRESS;
      ip.node.san.unstructured_name.p = ipBytes.data();
      ip.node.san.unstructured_name.len = ipBytes.size();
      dns.next = &ip;
    }
  }
  mbedtls_x509_san_list dns{};
  mbedtls_x509_san_list ip{};
  std::array<unsigned char, 4> ipBytes{};
};
// NOLINTEND(cppcoreguidelines-pro-type-union-access)

template <std::size_t N>
void appendText(std::array<char, N>& out, std::string_view text) {
  std::size_t len = std::strlen(out.data());
  for (const char c : text) {
    if (len + 1 >= N) {
      return;
    }
    out.at(len++) = c;
  }
  out.at(len) = '\0';
}

template <std::size_t N>
void appendNumber(std::array<char, N>& out, unsigned value, int width = 1) {
  std::array<char, 12> digits{};
  const auto r = std::to_chars(digits.data(), digits.data() + digits.size(), value);
  const auto len = static_cast<int>(r.ptr - digits.data());
  for (int i = len; i < width; ++i) {
    appendText(out, "0");
  }
  appendText(out, std::string_view(digits.data(), static_cast<std::size_t>(len)));
}

template <std::size_t N>
void formatTime(const mbedtls_x509_time& t, std::array<char, N>& out) {
  out.fill('\0');
  appendNumber(out, static_cast<unsigned>(t.year), 4);
  appendText(out, "-");
  appendNumber(out, static_cast<unsigned>(t.mon), 2);
  appendText(out, "-");
  appendNumber(out, static_cast<unsigned>(t.day), 2);
  appendText(out, " ");
  appendNumber(out, static_cast<unsigned>(t.hour), 2);
  appendText(out, ":");
  appendNumber(out, static_cast<unsigned>(t.min), 2);
  appendText(out, ":");
  appendNumber(out, static_cast<unsigned>(t.sec), 2);
}

bool equalsIgnoreCase(std::string_view a, std::string_view b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
           return std::tolower(static_cast<unsigned char>(x)) ==
                  std::tolower(static_cast<unsigned char>(y));
         });
}

// Calls `visit(type, bytes)` for every subjectAltName entry that parses.
// NOLINTBEGIN(cppcoreguidelines-pro-type-union-access): mbedTLS SAN union
template <typename Visit>
void forEachSan(const mbedtls_x509_crt& crt, Visit visit) {
  for (const mbedtls_x509_sequence* s = &crt.subject_alt_names; s != nullptr && s->buf.p != nullptr;
       s = s->next) {
    mbedtls_x509_subject_alternative_name san{};
    if (mbedtls_x509_parse_subject_alt_name(&s->buf, &san) != 0) {
      continue;
    }
    visit(san.type, std::string_view(reinterpret_cast<const char*>(  // NOLINT
                                         san.san.unstructured_name.p),
                                     san.san.unstructured_name.len));
    mbedtls_x509_free_subject_alt_name(&san);
  }
}
// NOLINTEND(cppcoreguidelines-pro-type-union-access)

}  // namespace

std::size_t generateKey(char* out, std::size_t capacity) {
  Key key;
  if (mbedtls_pk_setup(key.get(), mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) != 0 ||
      mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(*key.get()), rng, nullptr) != 0 ||
      mbedtls_pk_write_key_pem(key.get(), reinterpret_cast<unsigned char*>(out),  // NOLINT
                               capacity) != 0) {
    return 0;
  }
  return std::strlen(out);
}

std::size_t writeCsr(const char* keyPem, std::string_view host, uint32_t ipv4, char* out,
                     std::size_t capacity) {
  Key key;
  if (!key.parse(keyPem) || host.size() > 63) {
    return 0;
  }
  std::array<char, 80> subject{};
  appendText(subject, "CN=");
  appendText(subject, host);
  const Sans sans(host, ipv4);
  mbedtls_x509write_csr csr;
  mbedtls_x509write_csr_init(&csr);
  mbedtls_x509write_csr_set_md_alg(&csr, MBEDTLS_MD_SHA256);
  mbedtls_x509write_csr_set_key(&csr, key.get());
  int rc = mbedtls_x509write_csr_set_subject_name(&csr, subject.data());
  rc = rc != 0 ? rc : mbedtls_x509write_csr_set_subject_alternative_name(&csr, &sans.dns);
  rc = rc != 0 ? rc
               : mbedtls_x509write_csr_pem(&csr, reinterpret_cast<unsigned char*>(out),  // NOLINT
                                           capacity, rng, nullptr);
  mbedtls_x509write_csr_free(&csr);
  return rc == 0 ? std::strlen(out) : 0;
}

std::size_t writeSelfSigned(const char* keyPem, std::string_view host, char* out,
                            std::size_t capacity) {
  Key key;
  if (!key.parse(keyPem) || host.size() > 63) {
    return 0;
  }
  std::array<char, 100> name{};
  appendText(name, "CN=");
  appendText(name, host);
  appendText(name, ",O=Atrea controller");
  std::array<unsigned char, 16> serial{};
  randomBytes(serial.data(), serial.size());
  serial[0] &= 0x7FU;  // positive serial number
  const Sans sans(host, 0);
  mbedtls_x509write_cert crt;
  mbedtls_x509write_crt_init(&crt);
  mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
  mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
  mbedtls_x509write_crt_set_subject_key(&crt, key.get());
  mbedtls_x509write_crt_set_issuer_key(&crt, key.get());
  int rc = mbedtls_x509write_crt_set_subject_name(&crt, name.data());
  rc = rc != 0 ? rc : mbedtls_x509write_crt_set_issuer_name(&crt, name.data());
  rc = rc != 0 ? rc : mbedtls_x509write_crt_set_serial_raw(&crt, serial.data(), serial.size());
  // The clock may not be synced at first boot, so the validity window is fixed and wide.
  rc = rc != 0 ? rc : mbedtls_x509write_crt_set_validity(&crt, "20260101000000", "20460101000000");
  rc = rc != 0 ? rc : mbedtls_x509write_crt_set_basic_constraints(&crt, 0, -1);
  rc = rc != 0 ? rc : mbedtls_x509write_crt_set_key_usage(&crt, MBEDTLS_X509_KU_DIGITAL_SIGNATURE);
  rc = rc != 0 ? rc : mbedtls_x509write_crt_set_subject_alternative_name(&crt, &sans.dns);
  rc = rc != 0 ? rc
               : mbedtls_x509write_crt_pem(&crt, reinterpret_cast<unsigned char*>(out),  // NOLINT
                                           capacity, rng, nullptr);
  mbedtls_x509write_crt_free(&crt);
  return rc == 0 ? std::strlen(out) : 0;
}

bool describeCertificate(const char* certPem, CertInfo& info) {
  info = CertInfo{};
  Cert cert;
  if (certPem == nullptr || !cert.parse(certPem)) {
    return false;
  }
  const mbedtls_x509_crt& crt = *cert.get();
  mbedtls_x509_dn_gets(info.subject.data(), info.subject.size(), &crt.subject);
  mbedtls_x509_dn_gets(info.issuer.data(), info.issuer.size(), &crt.issuer);
  formatTime(crt.valid_from, info.notBefore);
  formatTime(crt.valid_to, info.notAfter);
  forEachSan(crt, [&info](int type, std::string_view value) {
    if (info.names[0] != '\0') {
      appendText(info.names, ", ");
    }
    if (type == MBEDTLS_X509_SAN_IP_ADDRESS && value.size() == 4) {
      for (std::size_t i = 0; i < 4; ++i) {
        appendNumber(info.names, static_cast<unsigned char>(value[i]));
        if (i < 3) {
          appendText(info.names, ".");
        }
      }
    } else if (type == MBEDTLS_X509_SAN_DNS_NAME) {
      appendText(info.names, value);
    }
  });
  info.selfSigned = crt.issuer_raw.len == crt.subject_raw.len &&
                    std::memcmp(crt.issuer_raw.p, crt.subject_raw.p, crt.subject_raw.len) == 0;
  const Sha256Digest digest = sha256(crt.raw.p, crt.raw.len);
  static constexpr std::string_view kHex = "0123456789ABCDEF";
  std::size_t pos = 0;
  for (std::size_t i = 0; i < digest.size(); ++i) {
    info.fingerprint.at(pos++) = kHex[digest.at(i) >> 4U];
    info.fingerprint.at(pos++) = kHex[digest.at(i) & 0x0FU];
    if (i + 1 < digest.size()) {
      info.fingerprint.at(pos++) = ':';
    }
  }
  return true;
}

CertProblem checkServerCertificate(std::string_view certPem, const char* keyPem,
                                   std::string_view host) {
  if (certPem.size() >= kMaxCertPem) {
    return CertProblem::kTooLarge;
  }
  Cert cert;
  Key key;
  if (!cert.parse(certPem)) {
    return CertProblem::kUnreadable;
  }
  const mbedtls_x509_crt& crt = *cert.get();
  if (!key.parse(keyPem) || mbedtls_pk_check_pair(&crt.pk, key.get(), rng, nullptr) != 0) {
    return CertProblem::kKeyMismatch;
  }
  bool named = false;
  forEachSan(crt, [&](int type, std::string_view value) {
    named = named || (type == MBEDTLS_X509_SAN_DNS_NAME && equalsIgnoreCase(value, host));
  });
  if (!named) {
    return CertProblem::kWrongName;
  }
  if (crt.MBEDTLS_PRIVATE(ca_istrue) != 0) {
    return CertProblem::kIsCa;
  }
  if ((crt.MBEDTLS_PRIVATE(ext_types) & MBEDTLS_X509_EXT_EXTENDED_KEY_USAGE) != 0 &&
      mbedtls_x509_crt_check_extended_key_usage(&crt, MBEDTLS_OID_SERVER_AUTH,
                                                MBEDTLS_OID_SIZE(MBEDTLS_OID_SERVER_AUTH)) != 0) {
    return CertProblem::kNotForServer;
  }
  return CertProblem::kNone;
}

const char* toString(CertProblem problem) {
  switch (problem) {
    case CertProblem::kNone:
      return "ok";
    case CertProblem::kUnreadable:
      return "not a PEM certificate";
    case CertProblem::kKeyMismatch:
      return "the certificate was issued for another key (request a new one from this controller)";
    case CertProblem::kWrongName:
      return "the certificate doesn't name atrea.local";
    case CertProblem::kIsCa:
      return "this is a CA certificate; upload the controller's certificate";
    case CertProblem::kNotForServer:
      return "the certificate isn't allowed for TLS servers (extended key usage)";
    case CertProblem::kTooLarge:
      return "the certificate is too large";
  }
  return "invalid certificate";
}

}  // namespace atrea::crypto
