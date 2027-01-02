// SPDX-License-Identifier: Apache-2.0
#include "atrea/crypto/x509.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <string>

#include "atrea/crypto/crypto.hpp"
#include "mbedtls/oid.h"
#include "mbedtls/pk.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/x509_csr.h"

namespace atrea::crypto {
namespace {

int testRng(void* /*ctx*/, unsigned char* out, std::size_t size) {
  randomBytes(out, size);
  return 0;
}

std::string newKey() {
  std::array<char, 512> pem{};
  const std::size_t n = generateKey(pem.data(), pem.size());
  EXPECT_GT(n, 0U);
  return std::string(pem.data(), n);
}

struct Pk {
  explicit Pk(const std::string& pem) {
    mbedtls_pk_init(&pk);
    EXPECT_EQ(mbedtls_pk_parse_key(&pk, reinterpret_cast<const unsigned char*>(pem.c_str()),
                                   pem.size() + 1, nullptr, 0, testRng, nullptr),
              0);
  }
  ~Pk() { mbedtls_pk_free(&pk); }
  Pk(const Pk&) = delete;
  Pk& operator=(const Pk&) = delete;
  mbedtls_pk_context pk{};
};

struct LeafOptions {
  const char* dns = "atrea.local";
  bool ca = false;
  bool clientAuthOnly = false;
};

// A certificate for `subjectKey`, signed by `issuerKey`, the way tools/local-ca makes them.
std::string issue(const std::string& subjectKey, const std::string& issuerKey,
                  const LeafOptions& o = {}) {
  Pk subject(subjectKey);
  Pk issuer(issuerKey);
  mbedtls_x509write_cert crt;
  mbedtls_x509write_crt_init(&crt);
  mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
  mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
  mbedtls_x509write_crt_set_subject_key(&crt, &subject.pk);
  mbedtls_x509write_crt_set_issuer_key(&crt, &issuer.pk);
  EXPECT_EQ(mbedtls_x509write_crt_set_subject_name(&crt, "CN=atrea.local"), 0);
  EXPECT_EQ(mbedtls_x509write_crt_set_issuer_name(&crt, "CN=Atrea local CA test"), 0);
  const unsigned char serial[] = {0x01, 0x02};  // NOLINT(cppcoreguidelines-avoid-c-arrays)
  EXPECT_EQ(mbedtls_x509write_crt_set_serial_raw(&crt, const_cast<unsigned char*>(serial), 2), 0);
  EXPECT_EQ(mbedtls_x509write_crt_set_validity(&crt, "20270101000000", "20290101000000"), 0);
  EXPECT_EQ(mbedtls_x509write_crt_set_basic_constraints(&crt, o.ca ? 1 : 0, -1), 0);
  mbedtls_x509_san_list san{};
  san.node.type = MBEDTLS_X509_SAN_DNS_NAME;
  san.node.san.unstructured_name.p = reinterpret_cast<unsigned char*>(const_cast<char*>(o.dns));
  san.node.san.unstructured_name.len = std::strlen(o.dns);
  EXPECT_EQ(mbedtls_x509write_crt_set_subject_alternative_name(&crt, &san), 0);
  mbedtls_asn1_sequence eku{};
  eku.buf.tag = MBEDTLS_ASN1_OID;
  eku.buf.p = reinterpret_cast<unsigned char*>(
      const_cast<char*>(o.clientAuthOnly ? MBEDTLS_OID_CLIENT_AUTH : MBEDTLS_OID_SERVER_AUTH));
  eku.buf.len = MBEDTLS_OID_SIZE(MBEDTLS_OID_SERVER_AUTH);
  EXPECT_EQ(mbedtls_x509write_crt_set_ext_key_usage(&crt, &eku), 0);
  std::array<char, kMaxCertPem> pem{};
  EXPECT_EQ(mbedtls_x509write_crt_pem(&crt, reinterpret_cast<unsigned char*>(pem.data()),
                                      pem.size(), testRng, nullptr),
            0);
  mbedtls_x509write_crt_free(&crt);
  return pem.data();
}

TEST(X509, CsrCarriesTheHostNameAndAddress) {
  const std::string key = newKey();
  std::array<char, 1024> csrPem{};
  const std::size_t n = writeCsr(key.c_str(), "atrea.local", 0xC0000202U, csrPem.data(),
                                 csrPem.size());  // 192.0.2.2
  ASSERT_GT(n, 0U);
  EXPECT_NE(std::string(csrPem.data()).find("BEGIN CERTIFICATE REQUEST"), std::string::npos);

  mbedtls_x509_csr csr;
  mbedtls_x509_csr_init(&csr);
  ASSERT_EQ(mbedtls_x509_csr_parse(&csr, reinterpret_cast<unsigned char*>(csrPem.data()), n + 1),
            0);
  std::array<char, 64> subject{};
  mbedtls_x509_dn_gets(subject.data(), subject.size(), &csr.subject);
  EXPECT_STREQ(subject.data(), "CN=atrea.local");
  int dns = 0;
  int ip = 0;
  for (const mbedtls_x509_sequence* s = &csr.subject_alt_names; s != nullptr && s->buf.p != nullptr;
       s = s->next) {
    mbedtls_x509_subject_alternative_name san{};
    ASSERT_EQ(mbedtls_x509_parse_subject_alt_name(&s->buf, &san), 0);
    if (san.type == MBEDTLS_X509_SAN_DNS_NAME) {
      ++dns;
    }
    if (san.type == MBEDTLS_X509_SAN_IP_ADDRESS) {
      ++ip;
      EXPECT_EQ(san.san.unstructured_name.p[3], 2);
    }
    mbedtls_x509_free_subject_alt_name(&san);
  }
  EXPECT_EQ(dns, 1);
  EXPECT_EQ(ip, 1);
  mbedtls_x509_csr_free(&csr);
  EXPECT_EQ(writeCsr("not a key", "atrea.local", 0, csrPem.data(), csrPem.size()), 0U);
}

TEST(X509, AcceptsACaSignedCertificateForTheDeviceKey) {
  const std::string device = newKey();
  const std::string ca = newKey();
  const std::string cert = issue(device, ca);
  EXPECT_EQ(checkServerCertificate(cert, device.c_str(), "atrea.local"), CertProblem::kNone);
  EXPECT_EQ(checkServerCertificate(cert, device.c_str(), "ATREA.local"), CertProblem::kNone);

  CertInfo info;
  ASSERT_TRUE(describeCertificate(cert.c_str(), info));
  EXPECT_STREQ(info.subject.data(), "CN=atrea.local");
  EXPECT_STREQ(info.issuer.data(), "CN=Atrea local CA test");
  EXPECT_STREQ(info.notAfter.data(), "2029-01-01 00:00:00");
  EXPECT_STREQ(info.names.data(), "atrea.local");
  EXPECT_FALSE(info.selfSigned);
  EXPECT_EQ(std::strlen(info.fingerprint.data()), 95U);
}

TEST(X509, RefusesCertificatesThatWouldBreakHttps) {
  const std::string device = newKey();
  const std::string other = newKey();
  const std::string ca = newKey();
  EXPECT_EQ(checkServerCertificate(issue(other, ca), device.c_str(), "atrea.local"),
            CertProblem::kKeyMismatch);
  EXPECT_EQ(
      checkServerCertificate(issue(device, ca, {"other.local"}), device.c_str(), "atrea.local"),
      CertProblem::kWrongName);
  EXPECT_EQ(checkServerCertificate(issue(device, ca, {"atrea.local", true}), device.c_str(),
                                   "atrea.local"),
            CertProblem::kIsCa);
  EXPECT_EQ(checkServerCertificate(issue(device, ca, {"atrea.local", false, true}), device.c_str(),
                                   "atrea.local"),
            CertProblem::kNotForServer);
  EXPECT_EQ(
      checkServerCertificate("-----BEGIN CERTIFICATE-----\nnope\n", device.c_str(), "atrea.local"),
      CertProblem::kUnreadable);
  EXPECT_EQ(checkServerCertificate(std::string(kMaxCertPem, 'A'), device.c_str(), "atrea.local"),
            CertProblem::kTooLarge);
  EXPECT_NE(std::string(toString(CertProblem::kKeyMismatch)).find("another key"),
            std::string::npos);
}

TEST(X509, SelfSignedCertificateServesTheDevice) {
  const std::string device = newKey();
  std::array<char, kMaxCertPem> pem{};
  ASSERT_GT(writeSelfSigned(device.c_str(), "atrea.local", pem.data(), pem.size()), 0U);
  EXPECT_EQ(checkServerCertificate(pem.data(), device.c_str(), "atrea.local"), CertProblem::kNone);
  CertInfo info;
  ASSERT_TRUE(describeCertificate(pem.data(), info));
  EXPECT_TRUE(info.selfSigned);
  EXPECT_STREQ(info.notAfter.data(), "2046-01-01 00:00:00");
}

}  // namespace
}  // namespace atrea::crypto
