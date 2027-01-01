// SPDX-License-Identifier: Apache-2.0
#include "atrea/crypto/crypto.hpp"

#include <cstdlib>
#include <cstring>

#include "mbedtls/md.h"

#if defined(ESP_PLATFORM)
#include "esp_random.h"
#else
#include <unistd.h>  // getentropy
#endif

namespace atrea::crypto {
namespace {

class Hmac {
 public:
  Hmac() { mbedtls_md_init(&ctx_); }
  ~Hmac() { mbedtls_md_free(&ctx_); }
  Hmac(const Hmac&) = delete;
  Hmac& operator=(const Hmac&) = delete;
  Hmac(Hmac&&) = delete;
  Hmac& operator=(Hmac&&) = delete;

  bool setup(const uint8_t* key, std::size_t keySize) {
    const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    return info != nullptr && mbedtls_md_setup(&ctx_, info, 1) == 0 &&
           mbedtls_md_hmac_starts(&ctx_, key, keySize) == 0;
  }
  bool mac(const uint8_t* a, std::size_t aSize, const uint8_t* b, std::size_t bSize,
           Sha256Digest& out) {
    return mbedtls_md_hmac_reset(&ctx_) == 0 && mbedtls_md_hmac_update(&ctx_, a, aSize) == 0 &&
           (bSize == 0 || mbedtls_md_hmac_update(&ctx_, b, bSize) == 0) &&
           mbedtls_md_hmac_finish(&ctx_, out.data()) == 0;
  }

 private:
  mbedtls_md_context_t ctx_{};
};

}  // namespace

void randomBytes(uint8_t* out, std::size_t size) {
#if defined(ESP_PLATFORM)
  esp_fill_random(out, size);
#else
  constexpr std::size_t kMaxChunk = 256;  // getentropy limit
  for (std::size_t done = 0; done < size;) {
    const std::size_t chunk = size - done < kMaxChunk ? size - done : kMaxChunk;
    if (getentropy(out + done, chunk) != 0) {
      std::abort();  // no safe fallback for missing entropy
    }
    done += chunk;
  }
#endif
}

bool pbkdf2Sha256(const uint8_t* password, std::size_t passwordSize, const uint8_t* salt,
                  std::size_t saltSize, uint32_t iterations, uint8_t* out, std::size_t outSize) {
  if (password == nullptr || salt == nullptr || out == nullptr || iterations == 0 ||
      saltSize > 64 || outSize == 0) {
    return false;
  }
  Hmac hmac;
  if (!hmac.setup(password, passwordSize)) {
    return false;
  }
  std::array<uint8_t, 68> saltAndIndex{};  // salt || INT(i), salt <= 64 bytes
  std::memcpy(saltAndIndex.data(), salt, saltSize);
  Sha256Digest u{};
  Sha256Digest t{};
  for (uint32_t block = 1, done = 0; done < outSize; ++block) {
    saltAndIndex.at(saltSize + 0) = static_cast<uint8_t>(block >> 24U);
    saltAndIndex.at(saltSize + 1) = static_cast<uint8_t>(block >> 16U);
    saltAndIndex.at(saltSize + 2) = static_cast<uint8_t>(block >> 8U);
    saltAndIndex.at(saltSize + 3) = static_cast<uint8_t>(block);
    if (!hmac.mac(saltAndIndex.data(), saltSize + 4, nullptr, 0, u)) {
      return false;
    }
    t = u;
    for (uint32_t i = 1; i < iterations; ++i) {
      if (!hmac.mac(u.data(), u.size(), nullptr, 0, u)) {
        return false;
      }
      for (std::size_t k = 0; k < t.size(); ++k) {
        t.at(k) ^= u.at(k);
      }
    }
    const std::size_t take = outSize - done < t.size() ? outSize - done : t.size();
    std::memcpy(out + done, t.data(), take);
    done += take;
  }
  return true;
}

Sha256Digest sha256(const uint8_t* data, std::size_t size) {
  Sha256Digest out{};
  const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (info == nullptr || mbedtls_md(info, data, size, out.data()) != 0) {
    std::abort();  // SHA-256 is always compiled in; failure means a broken build
  }
  return out;
}

bool constantTimeEqual(const uint8_t* a, const uint8_t* b, std::size_t size) {
  uint8_t diff = 0;
  for (std::size_t i = 0; i < size; ++i) {
    diff = static_cast<uint8_t>(diff | (a[i] ^ b[i]));
  }
  return diff == 0;
}

}  // namespace atrea::crypto
