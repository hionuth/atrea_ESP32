// SPDX-License-Identifier: Apache-2.0
#include "atrea/webapi/ota.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <string>

namespace atrea::webapi {
namespace {

// Start of an ESP32 app image as ESP-IDF lays it out: image header, segment header, app desc.
std::array<uint8_t, 256> image(const char* version, const char* project = "atrea_controller") {
  std::array<uint8_t, 256> b{};
  b[0] = 0xE9;  // image magic; chip id at 12..13 stays 0 (ESP32)
  const std::size_t desc = 32;
  b[desc + 0] = 0x32;  // esp_app_desc_t magic 0xABCD5432, little-endian
  b[desc + 1] = 0x54;
  b[desc + 2] = 0xCD;
  b[desc + 3] = 0xAB;
  std::memcpy(&b[desc + 16], version, std::strlen(version));
  std::memcpy(&b[desc + 48], project, std::strlen(project));
  return b;
}

constexpr OtaPolicy kPolicy{"atrea_controller", "0.2.0", 0x1C0000, false};

TEST(Ota, ReadsVersionAndProject) {
  const auto b = image("0.3.1");
  const auto info = readImageInfo(b.data(), b.size());
  ASSERT_TRUE(info.has_value());
  EXPECT_STREQ(info->version.data(), "0.3.1");
  EXPECT_STREQ(info->projectName.data(), "atrea_controller");
}

TEST(Ota, RejectsWhatIsntAnAppImage) {
  auto b = image("0.3.1");
  EXPECT_FALSE(readImageInfo(b.data(), kImageHeaderBytes - 1).has_value());  // too short
  b[0] = 0x7F;                                                               // e.g. an ELF file
  EXPECT_FALSE(readImageInfo(b.data(), b.size()).has_value());
  b = image("0.3.1");
  b[12] = 0x05;  // built for another chip (ESP32-C3)
  EXPECT_FALSE(readImageInfo(b.data(), b.size()).has_value());
  b = image("0.3.1");
  b[32] = 0;  // no app description
  EXPECT_FALSE(readImageInfo(b.data(), b.size()).has_value());
  b = image("0.3.\x01");  // not text
  EXPECT_FALSE(readImageInfo(b.data(), b.size()).has_value());
  EXPECT_FALSE(readImageInfo(nullptr, 200).has_value());
}

TEST(Ota, FieldsFillingAll32BytesAreRead) {
  const std::string longName(32, 'p');
  const auto b = image("1.0.0", longName.c_str());
  const auto info = readImageInfo(b.data(), b.size());
  ASSERT_TRUE(info.has_value());
  EXPECT_EQ(std::string(info->projectName.data()), longName);
}

TEST(Ota, ComparesVersions) {
  EXPECT_EQ(compareVersions("0.2.0", "0.2.0"), 0);
  EXPECT_EQ(compareVersions("0.10.0", "0.9.9"), 1);  // numeric, not text
  EXPECT_EQ(compareVersions("1.0.0", "0.99.99"), 1);
  EXPECT_EQ(compareVersions("0.2.0", "0.2.1"), -1);
  EXPECT_EQ(compareVersions("v0.2.0", "0.2.0"), 0);
  EXPECT_EQ(compareVersions("0.2.0-rc1", "0.2.0"), -1);
  EXPECT_EQ(compareVersions("0.2.0", "0.2.0-rc1"), 1);
  EXPECT_EQ(compareVersions("0.2.0-rc2", "0.2.0-rc1"), 1);
  for (const char* bad : {"", "1", "1.2", "1.2.", "1..2", "a.b.c", "1.2.3-", "1.2.3+x", "-1.2.3"}) {
    EXPECT_FALSE(compareVersions(bad, "0.2.0").has_value()) << bad;
  }
}

TEST(Ota, AcceptsNewerAndSameVersion) {
  for (const char* v : {"0.2.0", "0.2.1", "1.0.0"}) {
    const auto b = image(v);
    ImageInfo info;
    EXPECT_EQ(checkImage(b.data(), b.size(), 1'000'000, kPolicy, &info), OtaProblem::kNone) << v;
    EXPECT_STREQ(info.version.data(), v);
  }
}

TEST(Ota, RefusesWrongProjectDowngradeAndOversize) {
  auto b = image("0.3.0", "other_project");
  EXPECT_EQ(checkImage(b.data(), b.size(), 1'000'000, kPolicy), OtaProblem::kWrongProject);
  b = image("0.1.9");
  EXPECT_EQ(checkImage(b.data(), b.size(), 1'000'000, kPolicy), OtaProblem::kDowngrade);
  OtaPolicy allow = kPolicy;
  allow.allowDowngrade = true;
  EXPECT_EQ(checkImage(b.data(), b.size(), 1'000'000, allow), OtaProblem::kNone);
  b = image("0.3.0");
  EXPECT_EQ(checkImage(b.data(), b.size(), 0x1C0001, kPolicy), OtaProblem::kTooLarge);
  b = image("latest");
  EXPECT_EQ(checkImage(b.data(), b.size(), 1'000'000, kPolicy), OtaProblem::kBadVersion);
  b[0] = 0;
  EXPECT_EQ(checkImage(b.data(), b.size(), 1'000'000, kPolicy), OtaProblem::kNotAnImage);
  EXPECT_NE(std::string(toString(OtaProblem::kDowngrade)).find("older"), std::string::npos);
}

}  // namespace
}  // namespace atrea::webapi
