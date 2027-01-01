// SPDX-License-Identifier: Apache-2.0
//
// Cryptographic primitives used by authentication. Implemented with mbedTLS; no custom crypto.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace atrea::crypto {

using Sha256Digest = std::array<uint8_t, 32>;

/// Fills `out` with cryptographically secure random bytes (hardware RNG on the ESP32).
void randomBytes(uint8_t* out, std::size_t size);

/// PBKDF2-HMAC-SHA256 (RFC 8018). Returns false on invalid arguments or internal failure.
[[nodiscard]] bool pbkdf2Sha256(const uint8_t* password, std::size_t passwordSize,
                                const uint8_t* salt, std::size_t saltSize, uint32_t iterations,
                                uint8_t* out, std::size_t outSize);

[[nodiscard]] Sha256Digest sha256(const uint8_t* data, std::size_t size);

/// Compares in time independent of where the inputs differ.
[[nodiscard]] bool constantTimeEqual(const uint8_t* a, const uint8_t* b, std::size_t size);

}  // namespace atrea::crypto
