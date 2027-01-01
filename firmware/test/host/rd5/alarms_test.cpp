// SPDX-License-Identifier: Apache-2.0
#include "atrea/rd5/alarms.hpp"

#include <gtest/gtest.h>

#include "atrea/rd5/registers.hpp"

namespace atrea::rd5 {
namespace {

TEST(Alarms, TableMatchesAtreaDocument) {
  ASSERT_EQ(alarmCount(), 66U);  // chapter 3.1.3 lists 66 entries
  for (std::size_t i = 0; i < alarmCount(); ++i) {
    const auto& a = alarmAt(i);
    EXPECT_GE(a.address, kAlarmFirst);
    EXPECT_LE(a.address, kAlarmLast);
    ASSERT_NE(a.description, nullptr);
    if (i > 0) {
      EXPECT_LT(alarmAt(i - 1).address, a.address) << "table must be sorted and unique";
    }
  }
}

TEST(Alarms, Lookup) {
  const auto* filter = findAlarm(11122);
  ASSERT_NE(filter, nullptr);
  EXPECT_STREQ(filter->description, "Clogged filter");
  EXPECT_EQ(filter->severity, Severity::kWarning);
  EXPECT_EQ(findAlarm(11100)->severity, Severity::kAlarm);
  EXPECT_EQ(findAlarm(11113), nullptr);  // not documented
}

}  // namespace
}  // namespace atrea::rd5
