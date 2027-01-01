// SPDX-License-Identifier: Apache-2.0
#include "atrea/app/health.hpp"

#include <gtest/gtest.h>

#include <array>

namespace atrea::app {
namespace {

model::UnitState online() {
  model::UnitState s;
  s.link.online = true;
  return s;
}

Indicator of(const model::UnitState& a, const model::UnitState& b, bool provisioned = true) {
  const std::array<const model::UnitState*, 2> units{&a, &b};
  return aggregate({provisioned, false, units.data(), units.size()});
}

TEST(Health, SetupUntilProvisioned) {
  EXPECT_EQ(of(online(), online(), false), Indicator::kSetup);
  EXPECT_EQ(aggregate({true, false, nullptr, 0}), Indicator::kSetup);
}

TEST(Health, UpdatingWins) {
  EXPECT_EQ(aggregate({false, true, nullptr, 0}), Indicator::kUpdating);
}

TEST(Health, OkWhenAllOnlineWithoutAlarms) { EXPECT_EQ(of(online(), online()), Indicator::kOk); }

TEST(Health, WarningForWarningsOrOneUnitOffline) {
  auto filter = online();
  filter.alarms.set(11122 - rd5::kAlarmFirst);  // clogged filter (U)
  EXPECT_EQ(of(filter, online()), Indicator::kWarning);
  EXPECT_EQ(of(model::UnitState{}, online()), Indicator::kWarning);
}

TEST(Health, AlarmForAlarmsOrAllOffline) {
  auto overheating = online();
  overheating.alarms.set(0);  // D11100 unit overheating (A)
  EXPECT_EQ(of(overheating, online()), Indicator::kAlarm);
  EXPECT_EQ(of(model::UnitState{}, model::UnitState{}), Indicator::kAlarm);
}

TEST(Health, StaleAlarmsOfOfflineUnitIgnored) {
  model::UnitState offline;
  offline.alarms.set(0);
  EXPECT_EQ(of(offline, online()), Indicator::kWarning);
}

TEST(Health, UndocumentedBitIsAWarning) {
  auto odd = online();
  odd.alarms.set(11113 - rd5::kAlarmFirst);  // not in Atrea's table
  EXPECT_EQ(of(odd, online()), Indicator::kWarning);
}

TEST(Health, Names) {
  EXPECT_STREQ(toString(Indicator::kOk), "ok");
  EXPECT_STREQ(toString(Indicator::kAlarm), "alarm");
  EXPECT_STREQ(toString(Indicator::kSetup), "setup");
  EXPECT_STREQ(toString(Indicator::kWarning), "warning");
  EXPECT_STREQ(toString(Indicator::kUpdating), "updating");
  EXPECT_STREQ(toString(Indicator::kConfirm), "confirm");
}

}  // namespace
}  // namespace atrea::app
