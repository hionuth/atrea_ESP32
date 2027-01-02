// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/tls_identity.hpp"

#include <cstring>

#include "esp_log.h"
#include "nvs.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "tls";
constexpr const char* kNamespace = "tls";

template <std::size_t N>
bool loadString(nvs_handle_t h, const char* key, std::array<char, N>& out) {
  std::size_t size = N;
  return nvs_get_str(h, key, out.data(), &size) == ESP_OK;
}

bool storeCertificate(const char* pem) {
  nvs_handle_t h = 0;
  if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) {
    return false;
  }
  const bool ok = nvs_set_str(h, "cert", pem) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  return ok;
}

}  // namespace

bool loadOrCreateTlsIdentity(TlsIdentity& out) {
  nvs_handle_t h = 0;
  if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) {
    return false;
  }
  bool ok = loadString(h, "cert", out.certPem) && loadString(h, "key", out.keyPem);
  if (!ok) {
    ESP_LOGI(kTag, "no TLS identity stored, generating an ECDSA P-256 key and certificate for %s",
             kTlsHost);
    ok = crypto::generateKey(out.keyPem.data(), out.keyPem.size()) > 0 &&
         crypto::writeSelfSigned(out.keyPem.data(), kTlsHost, out.certPem.data(),
                                 out.certPem.size()) > 0 &&
         nvs_set_str(h, "cert", out.certPem.data()) == ESP_OK &&
         nvs_set_str(h, "key", out.keyPem.data()) == ESP_OK && nvs_commit(h) == ESP_OK;
    if (!ok) {
      ESP_LOGE(kTag, "certificate generation failed");
    }
  }
  nvs_close(h);
  if (ok) {
    crypto::CertInfo info;
    if (crypto::describeCertificate(out.certPem.data(), info)) {
      out.fingerprint = info.fingerprint;
      ESP_LOGI(kTag, "certificate %s, issued by %s, valid until %s",
               info.selfSigned ? "self-signed" : "from a CA", info.issuer.data(),
               info.notAfter.data());
    }
    ESP_LOGI(kTag, "certificate SHA-256 fingerprint: %s", out.fingerprint.data());
  }
  return ok;
}

crypto::CertProblem installCertificate(const TlsIdentity& id, std::string_view pem) {
  const crypto::CertProblem problem =
      crypto::checkServerCertificate(pem, id.keyPem.data(), kTlsHost);
  if (problem != crypto::CertProblem::kNone) {
    ESP_LOGW(kTag, "certificate refused: %s", crypto::toString(problem));
    return problem;
  }
  std::array<char, crypto::kMaxCertPem> copy{};
  std::memcpy(copy.data(), pem.data(), pem.size());  // size checked above (< kMaxCertPem)
  if (!storeCertificate(copy.data())) {
    return crypto::CertProblem::kTooLarge;  // NVS refused it
  }
  ESP_LOGI(kTag, "new certificate stored; it is used after the restart");
  return crypto::CertProblem::kNone;
}

bool restoreSelfSignedCertificate(const TlsIdentity& id) {
  std::array<char, crypto::kMaxCertPem> pem{};
  const bool ok = crypto::writeSelfSigned(id.keyPem.data(), kTlsHost, pem.data(), pem.size()) > 0 &&
                  storeCertificate(pem.data());
  if (ok) {
    ESP_LOGI(kTag, "self-signed certificate restored; it is used after the restart");
  }
  return ok;
}

}  // namespace atrea::platform
