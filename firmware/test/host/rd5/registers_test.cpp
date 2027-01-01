// SPDX-License-Identifier: Apache-2.0
#include "atrea/rd5/registers.hpp"

#include <gtest/gtest.h>

namespace atrea::rd5 {
namespace {

TEST(Registers, EnumDecoding) {
  EXPECT_EQ(toControlSource(2), ControlSource::kTemporary);
  EXPECT_FALSE(toControlSource(3).has_value());
  EXPECT_EQ(toMode(2), Mode::kVentilation);
  EXPECT_FALSE(toMode(8).has_value());
  EXPECT_EQ(toZone(0), Zone::kZone1);  // Atrea doc: 0 = zone 1 (TapHome disagrees)
  EXPECT_FALSE(toZone(3).has_value());
  EXPECT_EQ(toSeason(1), Season::kNonHeating);
  EXPECT_FALSE(toSeason(2).has_value());
  EXPECT_EQ(toFanControlMethod(0), FanControlMethod::kDirectSpeed);
  EXPECT_FALSE(toFanControlMethod(5).has_value());
}

TEST(Registers, EveryValueHasAName) {
  for (uint16_t raw = 0; raw <= 7; ++raw) {
    EXPECT_STRNE(toString(*toMode(raw)), "unknown");
  }
  for (uint16_t raw = 0; raw <= 2; ++raw) {
    EXPECT_STRNE(toString(*toControlSource(raw)), "unknown");
    EXPECT_STRNE(toString(*toZone(raw)), "unknown");
  }
  for (uint16_t raw = 0; raw <= 1; ++raw) {
    EXPECT_STRNE(toString(*toSeason(raw)), "unknown");
  }
  for (uint16_t raw = 0; raw <= 4; ++raw) {
    EXPECT_STRNE(toString(*toFanControlMethod(raw)), "unknown");
  }
}

TEST(Registers, Names) {
  EXPECT_STREQ(toString(Mode::kNightPrecooling), "night-precooling");
  EXPECT_STREQ(toString(ControlSource::kSchedule), "schedule");
  EXPECT_STREQ(toString(Season::kHeating), "heating");
  EXPECT_STREQ(toString(Zone::kBoth), "both");
  EXPECT_STREQ(toString(FanControlMethod::kConstantFlow), "constant-flow");
}

}  // namespace
}  // namespace atrea::rd5
