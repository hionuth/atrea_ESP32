// SPDX-License-Identifier: Apache-2.0
//
// The Mode A scheduler driving real control jobs against a fake RD5, on a simulated clock.
#include "atrea/schedule/unit_scheduler.hpp"

#include <gtest/gtest.h>

#include <functional>
#include <vector>

#include "../policy/fake_unit.hpp"
#include "local_time.hpp"

namespace atrea::schedule {
namespace {

using policy::test::FakeUnit;
using test::localAt;
using test::minuteOf;

void add(DayProgram& d, uint16_t hour, uint16_t minute, uint16_t power,
         rd5::Mode mode = rd5::Mode::kVentilation) {
  d.points.at(d.count++) = {static_cast<uint16_t>(hour * 60 + minute), power, mode};
}

WeekProgram workWeek() {
  WeekProgram w;
  for (int day = 0; day < 5; ++day) {
    add(w.days.at(day), 6, 30, 50);
    add(w.days.at(day), 8, 0, 20);
    add(w.days.at(day), 17, 0, 50);
    add(w.days.at(day), 22, 0, 25);
  }
  add(w.days.at(5), 9, 0, 45);
  return w;
}

// Runs scheduler + control job + fake unit. Time advances in 5 s slots; local time comes from
// `localMinute(nowMs)` so tests can model daylight-saving jumps.
struct House {
  explicit House(int64_t startMinute) : start(startMinute) {
    unit.now = &nowMs;
    unit.sources = {1, 1, 1, 1};  // the unit runs its own programme at first
    config.units.at(0).enabled = true;
    config.units.at(0).programs.at(0) = workWeek();
    config.units.at(0).programs.at(1) = workWeek();
    state = policy::test::configuredState(nowMs);
    poll();
  }
  void poll() {  // the monitor's regular control read
    const auto r = unit.read(modbus::FunctionCode::kReadHoldingRegisters, 10700, 8);
    model::apply(state, poll::BatchId::kControl, r, nowMs);
    for (auto id : {poll::BatchId::kConfig, poll::BatchId::kCoilConfig,
                    poll::BatchId::kCirculationDamper, poll::BatchId::kSeasonAndAverage}) {
      state.updatedAtMs.at(poll::index(id)) = nowMs;
    }
    state.link.lastOkMs = nowMs;
  }
  UnitScheduler::Inputs inputs() {
    UnitScheduler::Inputs in;
    in.config = &config;
    in.controllerMode = controllerMode;
    in.clockSynced = synced;
    in.now = localAt(localMinute(nowMs));
    in.state = &state;
    in.nowMs = nowMs;
    in.jobIdle = !job.wantsSlot();
    return in;
  }
  void step() {
    if (job.wantsSlot()) {
      if (job.step(unit, state, budget, true, nowMs)) {
        scheduler.onJobFinished(job.status());
      }
    } else if (const auto r = scheduler.tick(inputs())) {
      job.start(nextId++, *r, kSchedulerUser.data(), nowMs);
    }
    if (nowMs % 20'000 == 0) {
      poll();
    }
    nowMs += 5'000;
  }
  void runMinutes(int minutes) {
    for (int i = 0; i < minutes * 12; ++i) {
      step();
    }
  }
  void userChange(uint16_t power, uint16_t durationMin) {
    job.start(nextId++, {policy::Action::kSetPower, power, policy::Parameter::kPower, durationMin},
              "owner", nowMs);
    while (job.wantsSlot()) {
      if (job.step(unit, state, budget, true, nowMs)) {
        scheduler.onJobFinished(job.status());
      }
      nowMs += 5'000;
    }
  }
  std::vector<uint16_t> powerWrites() const {
    std::vector<uint16_t> v;
    for (const auto& w : unit.writes) {
      if (w.address == 10708) {
        v.push_back(w.value);
      }
    }
    return v;
  }

  int64_t start;
  std::function<int64_t(uint32_t)> localMinute = [this](uint32_t ms) {
    return start + static_cast<int64_t>(ms / 60'000);
  };
  uint32_t nowMs = 0;
  FakeUnit unit;
  model::UnitState state;
  ScheduleConfig config;
  policy::ControlJob job;
  policy::WriteBudget budget;
  UnitScheduler scheduler;
  bool controllerMode = true;
  bool synced = true;
  uint32_t nextId = 1;
};

TEST(UnitScheduler, TakesControlAndAppliesSwitchPoints) {
  House h(minuteOf(2027, 1, 4, 6, 0));  // Monday 06:00: Saturday's 45 % carries over
  h.runMinutes(5);
  ASSERT_GE(h.unit.writes.size(), 3U);
  EXPECT_EQ(h.unit.writes[0].address, 10700);  // power source -> Manual
  EXPECT_EQ(h.unit.writes[0].value, 0);
  EXPECT_EQ(h.unit.writes[1].address, 10701);  // mode source -> Manual
  EXPECT_EQ(h.powerWrites(), (std::vector<uint16_t>{45}));
  EXPECT_EQ(h.state.control.sources[0], rd5::ControlSource::kManual);
  h.runMinutes(30);  // 06:35
  EXPECT_EQ(h.powerWrites(), (std::vector<uint16_t>{45, 50}));
  const auto st = h.scheduler.status(h.inputs());
  EXPECT_TRUE(st.running);
  EXPECT_EQ(st.active->point.power, 50);
  EXPECT_EQ(st.next->startMinute, minuteOf(2027, 1, 4, 8, 0));
  EXPECT_EQ(st.override, UnitScheduler::Override::kNone);
}

TEST(UnitScheduler, ChangesFromElsewhereLastUntilTheNextSwitchPoint) {
  House h(minuteOf(2027, 1, 4, 7, 55));
  h.runMinutes(10);  // 08:05: 20 %
  ASSERT_EQ(h.powerWrites().back(), 20);
  h.unit.inEffect[0] = 70;  // someone on the unit's panel
  h.runMinutes(60);
  EXPECT_EQ(h.scheduler.status(h.inputs()).override, UnitScheduler::Override::kExternal);
  EXPECT_EQ(h.powerWrites().back(), 20);  // left alone
  h.runMinutes(9 * 60);                   // past 17:00
  EXPECT_EQ(h.powerWrites().back(), 50);
  EXPECT_EQ(h.scheduler.status(h.inputs()).override, UnitScheduler::Override::kNone);
}

TEST(UnitScheduler, AnAppChangeWithADurationEndsAndTheProgrammeReturns) {
  House h(minuteOf(2027, 1, 4, 8, 30));
  h.runMinutes(2);
  h.userChange(80, 30);
  EXPECT_EQ(h.scheduler.status(h.inputs()).override, UnitScheduler::Override::kApp);
  EXPECT_GT(h.scheduler.status(h.inputs()).overrideRemainingS, 1700U);
  h.runMinutes(20);
  EXPECT_EQ(h.state.control.power, 80);
  h.runMinutes(15);  // 30 min passed
  EXPECT_EQ(h.state.control.power, 20);
  EXPECT_EQ(h.scheduler.status(h.inputs()).override, UnitScheduler::Override::kNone);
}

TEST(UnitScheduler, NothingWithoutClockOrInModeB) {
  House h(minuteOf(2027, 1, 4, 8, 30));
  h.synced = false;
  h.runMinutes(10);
  EXPECT_TRUE(h.unit.writes.empty());
  EXPECT_STREQ(h.scheduler.status(h.inputs()).waiting, "the clock isn't synced yet");
  h.synced = true;
  h.controllerMode = false;
  h.runMinutes(10);
  EXPECT_TRUE(h.unit.writes.empty());
  EXPECT_FALSE(h.scheduler.status(h.inputs()).running);
}

TEST(UnitScheduler, WaitsForTheUnitsConfigurationAfterAStart) {
  House h(minuteOf(2027, 1, 4, 8, 30));
  h.state.updatedAtMs.at(poll::index(poll::BatchId::kCoilConfig)).reset();  // not read yet
  auto in = h.inputs();
  EXPECT_FALSE(h.scheduler.tick(in).has_value());  // nothing the policy would refuse
  h.poll();                                        // configuration read
  EXPECT_TRUE(h.scheduler.tick(h.inputs()).has_value());
}

TEST(UnitScheduler, ARestartMidDayWritesNothingNew) {
  House h(minuteOf(2027, 1, 4, 11, 0));
  h.runMinutes(5);
  const std::size_t before = h.unit.writes.size();
  h.scheduler = UnitScheduler{};  // reboot: the state in RAM is gone
  h.runMinutes(5);
  EXPECT_EQ(h.unit.writes.size(), before);  // current point re-applied: already in effect
  EXPECT_TRUE(h.scheduler.status(h.inputs()).running);
}

TEST(UnitScheduler, DaylightSavingChangesApplyEachPointOnce) {
  // Spring forward, 28 March 2027: 03:00 becomes 04:00. A point at 03:30 applies at 04:00.
  House spring(minuteOf(2027, 3, 28, 2, 50));
  spring.config.units.at(0).programs.at(0).days.at(6) = {};  // Sunday
  add(spring.config.units.at(0).programs.at(0).days.at(6), 3, 30, 60);
  spring.localMinute = [&spring](uint32_t ms) {
    const int64_t m = spring.start + static_cast<int64_t>(ms / 60'000);
    return m >= minuteOf(2027, 3, 28, 3, 0) ? m + 60 : m;
  };
  spring.runMinutes(30);  // local 02:50 .. 04:20
  EXPECT_EQ(spring.powerWrites(), (std::vector<uint16_t>{45, 60}));

  // Fall back, 31 October 2027: 04:00 becomes 03:00 again. The 03:30 point doesn't apply twice,
  // and the point before it doesn't come back either.
  House fall(minuteOf(2027, 10, 31, 3, 20));
  fall.config.units.at(0).programs.at(0).days.at(6) = {};
  add(fall.config.units.at(0).programs.at(0).days.at(6), 3, 30, 60);
  fall.localMinute = [&fall](uint32_t ms) {
    const int64_t m = fall.start + static_cast<int64_t>(ms / 60'000);
    const int64_t switchAt = minuteOf(2027, 10, 31, 4, 0);
    return m >= switchAt ? m - 60 : m;
  };
  fall.runMinutes(150);  // local 03:20 .. 03:59, 03:00 .. 04:50
  EXPECT_EQ(fall.powerWrites(), (std::vector<uint16_t>{45, 60}));
}

// Two weeks on an accelerated clock: the writes follow the programme exactly, with a restart in
// the middle of a day, and stay far below the daily budget.
TEST(UnitScheduler, TwoWeekRunMatchesTheProgramme) {
  House h(minuteOf(2027, 1, 4, 0, 0));  // Monday 00:00
  h.runMinutes(7 * 24 * 60 + 12 * 60);  // to Monday noon, week 2
  h.scheduler = UnitScheduler{};        // restart mid-day
  h.runMinutes(6 * 24 * 60 + 12 * 60);  // to Monday 00:00, week 3
  const auto writes = h.powerWrites();
  // First apply (Saturday's 45 carried over), then each weekday 50/20/50/25, Saturday 45.
  std::vector<uint16_t> expected{45};
  for (int week = 0; week < 2; ++week) {
    for (int day = 0; day < 5; ++day) {
      expected.insert(expected.end(), {50, 20, 50, 25});
    }
    expected.push_back(45);
  }
  EXPECT_EQ(writes, expected);
  EXPECT_LT(h.budget.usedToday(h.nowMs), 20);
}

}  // namespace
}  // namespace atrea::schedule
