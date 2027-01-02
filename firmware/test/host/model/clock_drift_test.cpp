// SPDX-License-Identifier: Apache-2.0
#include "atrea/model/clock_drift.hpp"

#include <gtest/gtest.h>

namespace atrea::model {
namespace {

Clock at(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi, uint8_t s) {
  return {y, mo, d, h, mi, s};
}

TEST(ClockDrift, CivilSecondsMatchUnixTime) {
  EXPECT_EQ(civilSeconds(at(2027, 1, 4, 12, 0, 0)), 1'799'064'000);  // 2027-01-04 12:00 (UTC)
  EXPECT_EQ(civilSeconds(at(2028, 2, 29, 0, 0, 0)), 1'835'395'200);  // leap day
  EXPECT_FALSE(civilSeconds(at(2027, 2, 29, 0, 0, 0)).has_value());
  EXPECT_FALSE(civilSeconds(at(2027, 13, 1, 0, 0, 0)).has_value());
  EXPECT_FALSE(civilSeconds(at(0, 0, 0, 0, 0, 0)).has_value());  // unit clock not read yet
}

TEST(ClockDrift, AccountsForTheTimeSinceTheUnitsClockWasRead) {
  const Clock unit = at(2027, 1, 4, 12, 5, 0);
  EXPECT_EQ(clockDriftS(unit, 0, at(2027, 1, 4, 12, 0, 0)), 300);   // 5 min fast
  EXPECT_EQ(clockDriftS(unit, 600, at(2027, 1, 4, 12, 15, 0)), 0);  // read 10 min ago, exact
  EXPECT_EQ(clockDriftS(at(2027, 1, 4, 23, 59, 30), 60, at(2027, 1, 5, 0, 1, 0)), -30);
  EXPECT_FALSE(clockDriftS(Clock{}, 0, at(2027, 1, 4, 12, 0, 0)).has_value());
}

}  // namespace
}  // namespace atrea::model
