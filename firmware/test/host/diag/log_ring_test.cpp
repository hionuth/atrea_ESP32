// SPDX-License-Identifier: Apache-2.0
#include "atrea/diag/log_ring.hpp"

#include <gtest/gtest.h>

#include <string>

namespace atrea::diag {
namespace {

template <std::size_t N>
std::string newest(const LogRing<N>& ring, std::size_t capacity = 1024) {
  std::string out(capacity, '\0');
  out.resize(ring.copyNewest(out.data(), capacity));
  return out;
}

TEST(LogRing, KeepsEverythingUntilFull) {
  LogRing<64> ring;
  EXPECT_EQ(newest(ring), "");
  ring.append("I (10) a: one\n");
  ring.append("I (20) a: tw");
  ring.append("o\n");
  EXPECT_EQ(newest(ring), "I (10) a: one\nI (20) a: two\n");
}

TEST(LogRing, DropsTheOldestAndStartsAtALine) {
  LogRing<32> ring;
  for (int i = 0; i < 10; ++i) {
    ring.append("line " + std::to_string(i) + "\n");
  }
  const std::string text = newest(ring);
  EXPECT_LE(text.size(), 32U);
  EXPECT_EQ(text.rfind("line 9\n"), text.size() - 7);
  EXPECT_EQ(text.rfind("line", 0), 0U) << text;  // no partial first line
  EXPECT_EQ(ring.totalBytes(), 70U);
}

TEST(LogRing, CapacityOfTheCallerLimitsTheCopy) {
  LogRing<256> ring;
  ring.append("first line\nsecond line\nthird\n");
  EXPECT_EQ(newest(ring, 14), "third\n");  // "nd line\nthird\n" -> from the line start
}

TEST(LogRing, StripsColourCodesAndCarriageReturns) {
  LogRing<128> ring;
  ring.append("\x1b[0;32mI (5) wifi: up\x1b[0m\r\n");
  EXPECT_EQ(newest(ring), "I (5) wifi: up\n");
}

}  // namespace
}  // namespace atrea::diag
