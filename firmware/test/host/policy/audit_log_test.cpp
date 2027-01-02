// SPDX-License-Identifier: Apache-2.0
#include "atrea/policy/audit_log.hpp"

#include <gtest/gtest.h>

#include <vector>

namespace atrea::policy {
namespace {

AuditEntry entry(uint16_t value) {
  AuditEntry e;
  e.epochS = 1'800'000'000U + value;
  e.uptimeS = value;
  std::memcpy(e.user.data(), "owner", 5);
  e.unit = 2;
  e.action = 1;
  e.result = 2;
  e.value = value;
  e.previous = static_cast<uint16_t>(value - 1);
  return e;
}

TEST(AuditLog, KeepsTheNewestEntries) {
  AuditLog<3> log;
  for (uint16_t v = 1; v <= 5; ++v) {
    log.add(entry(v));
  }
  ASSERT_EQ(log.size(), 3U);
  EXPECT_EQ(log.newest(0).value, 5);
  EXPECT_EQ(log.newest(2).value, 3);
}

TEST(AuditLog, SurvivesARoundTripThroughStorage) {
  AuditLog<4> log;
  for (uint16_t v = 1; v <= 6; ++v) {
    log.add(entry(v));
  }
  std::vector<uint8_t> blob(AuditLog<4>::kSerializedMax);
  const std::size_t n = log.serialize(blob.data(), blob.size());
  ASSERT_EQ(n, 2 + 4 * AuditLog<4>::kRecordSize);
  AuditLog<4> loaded;
  ASSERT_TRUE(loaded.deserialize(blob.data(), n));
  ASSERT_EQ(loaded.size(), 4U);
  EXPECT_EQ(loaded.newest(0).value, 6);
  EXPECT_EQ(loaded.newest(3).value, 3);
  EXPECT_STREQ(loaded.newest(0).user.data(), "owner");
  EXPECT_EQ(loaded.newest(0).epochS, 1'800'000'006U);

  EXPECT_FALSE(loaded.deserialize(blob.data(), n - 1));  // truncated
  blob[0] = 9;                                           // unknown format
  EXPECT_FALSE(loaded.deserialize(blob.data(), n));
  EXPECT_EQ(loaded.size(), 4U);                   // unchanged
  EXPECT_EQ(log.serialize(blob.data(), 10), 0U);  // too small
}

}  // namespace
}  // namespace atrea::policy
