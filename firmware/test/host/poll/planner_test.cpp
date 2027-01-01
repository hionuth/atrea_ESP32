// SPDX-License-Identifier: Apache-2.0
#include "atrea/poll/planner.hpp"

#include <gtest/gtest.h>

#include <map>
#include <set>

namespace atrea::poll {
namespace {

constexpr uint32_t kSpacing = PollPlanner::kDefaultSpacingMs;

TEST(Batches, FitModbusLimitsAndRd5Map) {
  for (const auto& b : allBatches()) {
    EXPECT_EQ(&batch(b.id), &b) << b.name;
    EXPECT_GE(b.count, 1);
    EXPECT_LE(b.count, modbus::kMaxReadRegisters);
  }
  EXPECT_EQ(batch(BatchId::kControl).address, 10700);
  EXPECT_EQ(batch(BatchId::kAlarmsB).address + batch(BatchId::kAlarmsB).count - 1, 11184);
}

TEST(Planner, ConfigurationComesFirstAfterReset) {
  PollPlanner p;
  p.reset(1000);
  std::set<BatchId> first;
  uint32_t t = 1000;
  for (int i = 0; i < 6; ++i, t += kSpacing) {
    first.insert(*p.next(t));
  }
  EXPECT_TRUE(first.count(BatchId::kConfig));
  EXPECT_TRUE(first.count(BatchId::kCoilConfig));
  EXPECT_FALSE(first.count(BatchId::kTemperatures));
}

TEST(Planner, EnforcesSpacing) {
  PollPlanner p;
  p.reset(0);
  ASSERT_TRUE(p.next(0).has_value());
  EXPECT_FALSE(p.next(kSpacing - 1).has_value());
  EXPECT_EQ(p.msUntilSlot(kSpacing - 1), 1U);
  EXPECT_TRUE(p.next(kSpacing).has_value());
}

TEST(Planner, ResetKeepsSpacingAcrossReconnects) {
  PollPlanner p;
  p.reset(0);
  ASSERT_TRUE(p.next(0).has_value());
  p.reset(1000);  // reconnect one second later
  EXPECT_FALSE(p.next(1000).has_value());
  EXPECT_TRUE(p.next(kSpacing).has_value());
}

TEST(Planner, WritesTakeASlot) {
  PollPlanner p;
  p.reset(0);
  EXPECT_TRUE(p.claimSlotForWrite(0));
  EXPECT_FALSE(p.claimSlotForWrite(100));
  EXPECT_FALSE(p.next(100).has_value());
  EXPECT_TRUE(p.next(kSpacing).has_value());
}

TEST(Planner, SteadyStateRespectsRd5Budget) {
  // Simulate one hour with a request every time a slot frees up.
  PollPlanner p;
  p.reset(0);
  std::map<BatchId, int> runs;
  int slots = 0;
  for (uint32_t t = 0; t < 3'600'000; t += 100) {
    if (auto id = p.next(t)) {
      ++runs[*id];
      ++slots;
    }
  }
  EXPECT_LE(slots, 3600 / 5 + 1);                     // never more than one batch per 5 s
  EXPECT_NEAR(runs[BatchId::kControl], 180, 6);       // every 20 s
  EXPECT_NEAR(runs[BatchId::kTemperatures], 180, 6);  // every 20 s
  EXPECT_NEAR(runs[BatchId::kAlarmsA], 60, 3);        // every 60 s
  EXPECT_NEAR(runs[BatchId::kAirflow], 40, 3);        // every 90 s
  EXPECT_EQ(runs[BatchId::kConfig], 1);               // at connect, then every 6 h
  // Headroom for writes: the polls alone leave at least 10 % of slots idle.
  EXPECT_LE(slots, 3600 / 5 * 9 / 10);
}

TEST(Planner, SurvivesMillisecondWrapAround) {
  PollPlanner p;
  const uint32_t nearWrap = 0xFFFFFFFFU - 2000U;
  p.reset(nearWrap);
  ASSERT_TRUE(p.next(nearWrap).has_value());
  EXPECT_FALSE(p.next(nearWrap + 4000U).has_value());  // wraps past zero
  EXPECT_TRUE(p.next(nearWrap + kSpacing).has_value());
}

TEST(Planner, ExpediteMakesBatchNext) {
  PollPlanner p;
  p.reset(0);
  for (uint32_t t = 0; t < 120'000; t += kSpacing) {
    (void)p.next(t);
  }
  p.expedite(BatchId::kControl, 120'000);
  EXPECT_EQ(p.next(120'000), BatchId::kControl);
}

}  // namespace
}  // namespace atrea::poll
