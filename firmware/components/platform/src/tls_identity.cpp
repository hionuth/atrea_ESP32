// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/tls_identity.hpp"

#include <cstring>

#include "esp_log.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/ecp.h"
#include "mbedtls/entropy.h"
#include "mbedtls/pk.h"
#include "mbedtls/sha256.h"
#include "mbedtls/x509_crt.h"
#include "nvs.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "tls";
constexpr const char* kNamespace = "tls";
constexpr const char* kHost = "atrea.local";

// RAII holders for the mbedTLS contexts used during generation.
struct Generator {
  Generator() {
    mbedtls_entropy_init(&entropy);
    mbedtls_ctr_drbg_init(&drbg);
    mbedtls_pk_init(&key);
    mbedtls_x509write_crt_init(&crt);
  }
  ~Generator() {
    mbedtls_x509write_crt_free(&crt);
    mbedtls_pk_free(&key);
    mbedtls_ctr_drbg_free(&drbg);
    mbedtls_entropy_free(&entropy);
  }
  Generator(const Generator&) = delete;
  Generator& operator=(const Generator&) = delete;
  Generator(Generator&&) = delete;
  Generator& operator=(Generator&&) = delete;

  mbedtls_entropy_context entropy{};
  mbedtls_ctr_drbg_context drbg{};
  mbedtls_pk_context key{};
  mbedtls_x509write_cert crt{};
};

bool generate(TlsIdentity& out) {
  Generator g;
  static constexpr char kPers[] = "atrea-tls";  // NOLINT(cppcoreguidelines-avoid-c-arrays)
  std::array<unsigned char, 16> serial{};
  mbedtls_x509_san_list san{};
  san.node.type = MBEDTLS_X509_SAN_DNS_NAME;
  san.node.san.unstructured_name.p = reinterpret_cast<unsigned char*>(
      const_cast<char*>(kHost));  // NOLINT: mbedTLS API takes non-const
  san.node.san.unstructured_name.len = std::strlen(kHost);
  san.next = nullptr;

  int rc = mbedtls_ctr_drbg_seed(&g.drbg, mbedtls_entropy_func, &g.entropy,
                                 reinterpret_cast<const unsigned char*>(kPers),  // NOLINT
                                 sizeof(kPers) - 1);
  rc = rc != 0 ? rc : mbedtls_pk_setup(&g.key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY));
  rc = rc != 0 ? rc
               : mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(g.key),
                                     mbedtls_ctr_drbg_random, &g.drbg);
  rc = rc != 0 ? rc : mbedtls_ctr_drbg_random(&g.drbg, serial.data(), serial.size());
  serial[0] &= 0x7F;  // positive serial number
  if (rc == 0) {
    mbedtls_x509write_crt_set_version(&g.crt, MBEDTLS_X509_CRT_VERSION_3);
    mbedtls_x509write_crt_set_md_alg(&g.crt, MBEDTLS_MD_SHA256);
    mbedtls_x509write_crt_set_subject_key(&g.crt, &g.key);
    mbedtls_x509write_crt_set_issuer_key(&g.crt, &g.key);
  }
  rc = rc != 0
           ? rc
           : mbedtls_x509write_crt_set_subject_name(&g.crt, "CN=atrea.local,O=Atrea controller");
  rc = rc != 0 ? rc
               : mbedtls_x509write_crt_set_issuer_name(&g.crt, "CN=atrea.local,O=Atrea controller");
  rc = rc != 0 ? rc : mbedtls_x509write_crt_set_serial_raw(&g.crt, serial.data(), serial.size());
  // The clock may not be synced at first boot, so the validity window is fixed and wide.
  rc =
      rc != 0 ? rc : mbedtls_x509write_crt_set_validity(&g.crt, "20260101000000", "20460101000000");
  rc = rc != 0 ? rc : mbedtls_x509write_crt_set_basic_constraints(&g.crt, 0, -1);
  rc =
      rc != 0 ? rc : mbedtls_x509write_crt_set_key_usage(&g.crt, MBEDTLS_X509_KU_DIGITAL_SIGNATURE);
  rc = rc != 0 ? rc : mbedtls_x509write_crt_set_subject_alternative_name(&g.crt, &san);
  rc = rc != 0 ? rc
               : mbedtls_x509write_crt_pem(
                     &g.crt,
                     reinterpret_cast<unsigned char*>(out.certPem.data()),  // NOLINT
                     out.certPem.size(), mbedtls_ctr_drbg_random, &g.drbg);
  rc = rc != 0 ? rc
               : mbedtls_pk_write_key_pem(
                     &g.key, reinterpret_cast<unsigned char*>(out.keyPem.data()),  // NOLINT
                     out.keyPem.size());
  if (rc != 0) {
    ESP_LOGE(kTag, "certificate generation failed: -0x%04x", static_cast<unsigned>(-rc));
    return false;
  }
  return true;
}

void computeFingerprint(TlsIdentity& id) {
  mbedtls_x509_crt crt;
  mbedtls_x509_crt_init(&crt);
  if (mbedtls_x509_crt_parse(&crt,
                             reinterpret_cast<const unsigned char*>(id.certPem.data()),  // NOLINT
                             std::strlen(id.certPem.data()) + 1) == 0) {
    std::array<unsigned char, 32> digest{};
    mbedtls_sha256(crt.raw.p, crt.raw.len, digest.data(), 0);
    constexpr char kHex[] = "0123456789ABCDEF";  // NOLINT(cppcoreguidelines-avoid-c-arrays)
    std::size_t pos = 0;
    for (std::size_t i = 0; i < digest.size() && pos + 3 <= id.fingerprint.size(); ++i) {
      id.fingerprint[pos++] = kHex[digest[i] >> 4U];    // NOLINT
      id.fingerprint[pos++] = kHex[digest[i] & 0x0FU];  // NOLINT
      if (i + 1 < digest.size()) {
        id.fingerprint[pos++] = ':';
      }
    }
    id.fingerprint[pos] = '\0';
  }
  mbedtls_x509_crt_free(&crt);
}

template <std::size_t N>
bool loadString(nvs_handle_t h, const char* key, std::array<char, N>& out) {
  std::size_t size = N;
  return nvs_get_str(h, key, out.data(), &size) == ESP_OK;
}

}  // namespace

bool loadOrCreateTlsIdentity(TlsIdentity& out) {
  nvs_handle_t h = 0;
  if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) {
    return false;
  }
  bool ok = loadString(h, "cert", out.certPem) && loadString(h, "key", out.keyPem);
  if (!ok) {
    ESP_LOGI(kTag, "no TLS identity stored, generating an ECDSA P-256 certificate for %s", kHost);
    ok = generate(out) && nvs_set_str(h, "cert", out.certPem.data()) == ESP_OK &&
         nvs_set_str(h, "key", out.keyPem.data()) == ESP_OK && nvs_commit(h) == ESP_OK;
  }
  nvs_close(h);
  if (ok) {
    computeFingerprint(out);
    ESP_LOGI(kTag, "certificate SHA-256 fingerprint: %s", out.fingerprint.data());
  }
  return ok;
}

}  // namespace atrea::platform
