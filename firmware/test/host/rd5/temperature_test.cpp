// SPDX-License-Identifier: Apache-2.0
#include "atrea/rd5/temperature.hpp"

#include <gtest/gtest.h>

namespace atrea::rd5 {
namespace {

TEST(DecodeTemperature, PositiveValues) {
  EXPECT_EQ(decodeTemperature(0), DeciCelsius{0});
  EXPECT_EQ(decodeTemperature(225), DeciCelsius{225});  // Atrea example: 22.5 degrees C
  EXPECT_EQ(decodeTemperature(1300), DeciCelsius{1300});
}

TEST(DecodeTemperature, NegativeValuesAreTwosComplement) {
  EXPECT_EQ(decodeTemperature(65535), DeciCelsius{-1});    // -0.1
  EXPECT_EQ(decodeTemperature(65486), DeciCelsius{-50});   // -5.0
  EXPECT_EQ(decodeTemperature(65036), DeciCelsius{-500});  // -50.0, documented minimum
}

TEST(DecodeTemperature, OutOfRangeIsRejected) {
  EXPECT_FALSE(decodeTemperature(1301).has_value());
  EXPECT_FALSE(decodeTemperature(32767).has_value());
  EXPECT_FALSE(decodeTemperature(32768).has_value());
  EXPECT_FALSE(decodeTemperature(65035).has_value());
}

TEST(DecodeTemperature, CelsiusConversion) {
  const auto t = decodeTemperature(143);  // 14.3, outdoor reading from the 380 ECV5 web UI
  ASSERT_TRUE(t.has_value());
  EXPECT_FLOAT_EQ(t->celsius(), 14.3F);
}

}  // namespace
}  // namespace atrea::rd5
