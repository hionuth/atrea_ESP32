// SPDX-License-Identifier: Apache-2.0
#include "atrea/crypto/crypto.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace atrea::crypto {
namespace {

std::string hex(const uint8_t* data, std::size_t size) {
  static constexpr char kHex[] = "0123456789abcdef";  // NOLINT(cppcoreguidelines-avoid-c-arrays)
  std::string out;
  for (std::size_t i = 0; i < size; ++i) {
    out += kHex[data[i] >> 4U];  // NOLINT(cppcoreguidelines-pro-bounds-constant-array-index)
    out += kHex[data[i] & 15U];  // NOLINT(cppcoreguidelines-pro-bounds-constant-array-index)
  }
  return out;
}

std::string pbkdf2(const std::string& password, const std::string& salt, uint32_t iterations,
                   std::size_t size) {
  std::vector<uint8_t> out(size);
  EXPECT_TRUE(pbkdf2Sha256(reinterpret_cast<const uint8_t*>(password.data()), password.size(),
                           reinterpret_cast<const uint8_t*>(salt.data()), salt.size(), iterations,
                           out.data(), out.size()));
  return hex(out.data(), out.size());
}

// Reference values computed independently with Python's hashlib.pbkdf2_hmac.
TEST(Crypto, Pbkdf2Sha256Vectors) {
  EXPECT_EQ(pbkdf2("password", "salt", 1, 32),
            "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
  EXPECT_EQ(pbkdf2("password", "salt", 2, 32),
            "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");
  EXPECT_EQ(pbkdf2("password", "salt", 4096, 32),
            "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");
  EXPECT_EQ(pbkdf2("passwordPASSWORDpassword", "saltSALTsaltSALTsaltSALTsaltSALTsalt", 4096, 40),
            "348c89dbcbd32b2f32d814b8116e84cf2b17347ebc1800181c4e2a1fb8dd53e1c635518c7dac47e9");
}

TEST(Crypto, Pbkdf2RejectsBadArguments) {
  uint8_t out[32];                // NOLINT(cppcoreguidelines-avoid-c-arrays)
  const uint8_t salt[] = {1, 2};  // NOLINT(cppcoreguidelines-avoid-c-arrays)
  EXPECT_FALSE(pbkdf2Sha256(salt, 2, salt, 2, 0, out, sizeof(out)));
  EXPECT_FALSE(pbkdf2Sha256(nullptr, 0, salt, 2, 1, out, sizeof(out)));
}

TEST(Crypto, Sha256Vector) {
  const std::string abc = "abc";
  const auto d = sha256(reinterpret_cast<const uint8_t*>(abc.data()), abc.size());
  EXPECT_EQ(hex(d.data(), d.size()),
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST(Crypto, RandomBytesDiffer) {
  std::array<uint8_t, 32> a{};
  std::array<uint8_t, 32> b{};
  randomBytes(a.data(), a.size());
  randomBytes(b.data(), b.size());
  EXPECT_NE(a, b);
}

TEST(Crypto, ConstantTimeEqual) {
  const uint8_t a[] = {1, 2, 3};  // NOLINT(cppcoreguidelines-avoid-c-arrays)
  const uint8_t b[] = {1, 2, 4};  // NOLINT(cppcoreguidelines-avoid-c-arrays)
  EXPECT_TRUE(constantTimeEqual(a, a, 3));
  EXPECT_FALSE(constantTimeEqual(a, b, 3));
}

}  // namespace
}  // namespace atrea::crypto
