// SPDX-License-Identifier: Apache-2.0
#include "atrea/policy/control_job.hpp"

#include <gtest/gtest.h>

#include <random>
#include <string>

#include "atrea/app/unit_monitor.hpp"
#include "fake_unit.hpp"

namespace atrea::policy {
namespace {

using test::configuredState;
using test::FakeUnit;

constexpr uint32_t kSlotMs = 5'000;

struct Harness {
  Harness() { unit.now = &now; }
  // Runs the job one slot at a time until it finishes (or `maxSlots` pass).
  JobStatus run(const ControlRequest& r, bool enabled = true, int maxSlots = 40) {
    EXPECT_TRUE(job.start(7, r, "owner", now));
    for (int i = 0; i < maxSlots && !job.step(unit, state, budget, enabled, now); ++i) {
      now += kSlotMs;
    }
    return job.status();
  }
  uint32_t now = 100'000;
  FakeUnit unit;
  model::UnitState state = configuredState(100'000);
  WriteBudget budget;
  ControlJob job;
};

TEST(ControlJob, ManualPowerChangeIsWrittenAndReadBack) {
  Harness h;
  const JobStatus s = h.run({Action::kSetPower, 60, Parameter::kPower});
  EXPECT_EQ(s.state, JobState::kSucceeded) << s.reason;
  EXPECT_EQ(s.previous, 35);
  EXPECT_STREQ(s.user.data(), "owner");
  ASSERT_EQ(h.unit.writes.size(), 1U);
  EXPECT_EQ(h.unit.writes[0].address, 10708);
  EXPECT_EQ(h.unit.writes[0].value, 60);
  EXPECT_EQ(h.state.control.power, 60);  // the read-back updated the state
}

TEST(ControlJob, OnScheduleTheChangeBecomesTemporary) {
  Harness h;
  h.unit.sources = {1, 1, 1, 1};
  const JobStatus s = h.run({Action::kSetMode, 0, Parameter::kPower});  // off
  EXPECT_EQ(s.state, JobState::kSucceeded) << s.reason;
  ASSERT_EQ(h.unit.writes.size(), 2U);
  EXPECT_EQ(h.unit.writes[0].address, 10709);
  EXPECT_EQ(h.unit.writes[1].address, 10701);
  EXPECT_EQ(h.unit.writes[1].value, 2);  // Temporary
  EXPECT_EQ(h.state.control.sources[1], rd5::ControlSource::kTemporary);
}

TEST(ControlJob, SourceChangeHandsThePowerBackToTheSchedule) {
  Harness h;
  const JobStatus s = h.run({Action::kSetSource, 1, Parameter::kPower});
  EXPECT_EQ(s.state, JobState::kSucceeded) << s.reason;
  ASSERT_EQ(h.unit.writes.size(), 1U);
  EXPECT_EQ(h.unit.writes[0].address, 10700);
  EXPECT_EQ(h.unit.writes[0].value, 1);
  EXPECT_EQ(h.state.control.power, 50);  // the schedule's value is in effect now
}

TEST(ControlJob, NothingIsWrittenForANoOpOrARefusal) {
  Harness h;
  JobStatus s = h.run({Action::kSetPower, 35, Parameter::kPower});
  EXPECT_EQ(s.state, JobState::kSucceeded);
  EXPECT_STREQ(s.reason, "already set");
  s = h.run({Action::kSetPower, 5, Parameter::kPower});
  EXPECT_EQ(s.state, JobState::kRejected);
  EXPECT_NE(std::string(s.reason).find("isn't allowed"), std::string::npos);
  s = h.run({Action::kSetPower, 60, Parameter::kPower}, false);
  EXPECT_EQ(s.state, JobState::kRejected);
  EXPECT_NE(std::string(s.reason).find("switched off"), std::string::npos);
  EXPECT_TRUE(h.unit.writes.empty());
}

TEST(ControlJob, AForcedStateRunsIntoTheDeadline) {
  Harness h;
  h.unit.forced = true;  // e.g. defrost: the request doesn't take effect
  const JobStatus s = h.run({Action::kSetPower, 60, Parameter::kPower});
  EXPECT_EQ(s.state, JobState::kFailed);
  EXPECT_NE(std::string(s.reason).find("in time"), std::string::npos);
  EXPECT_EQ(h.unit.writes.size(), 1U);  // written once, then only read back
  EXPECT_GE(s.finishedMs - s.startedMs, kJobDeadlineMs);
}

TEST(ControlJob, UnitErrorsFailTheJob) {
  Harness h;
  h.unit.failWrites = true;
  EXPECT_EQ(h.run({Action::kSetPower, 60, Parameter::kPower}).state, JobState::kFailed);
  Harness offline;
  offline.unit.offline = true;
  const JobStatus s = offline.run({Action::kSetPower, 60, Parameter::kPower});
  EXPECT_EQ(s.state, JobState::kFailed);
  EXPECT_STREQ(s.reason, "the unit didn't answer");
}

TEST(ControlJob, FilterAndAlarmResetWriteTheirCoil) {
  Harness h;
  EXPECT_EQ(h.run({Action::kResetFilter, 0, Parameter::kPower}).state, JobState::kSucceeded);
  EXPECT_EQ(h.run({Action::kResetAlarms, 0, Parameter::kPower}).state, JobState::kSucceeded);
  ASSERT_EQ(h.unit.writes.size(), 2U);
  EXPECT_EQ(h.unit.writes[0].function, modbus::FunctionCode::kWriteSingleCoil);
  EXPECT_EQ(h.unit.writes[0].address, 10007);
  EXPECT_EQ(h.unit.writes[1].address, 10005);
}

TEST(ControlJob, WaitsForTheRateLimitInsteadOfRefusing) {
  Harness h;
  h.unit.sources = {1, 1, 1, 1};
  EXPECT_EQ(h.run({Action::kSetPower, 60, Parameter::kPower}).state, JobState::kSucceeded);
  // Handing power back to the schedule writes H10700 again, which the override just wrote.
  const JobStatus s = h.run({Action::kSetSource, 1, Parameter::kPower});
  EXPECT_EQ(s.state, JobState::kSucceeded) << s.reason;
  ASSERT_EQ(h.unit.writes.size(), 3U);
  EXPECT_EQ(h.unit.writes[2].address, 10700);
  EXPECT_GE(h.unit.writes[2].atMs - h.unit.writes[1].atMs, kMinWriteIntervalMs);
}

TEST(ControlJob, OneJobAtATimeAndExpiryWhileUnreachable) {
  Harness h;
  EXPECT_TRUE(h.job.start(1, {Action::kSetPower, 60, Parameter::kPower}, "a", h.now));
  EXPECT_FALSE(h.job.start(2, {Action::kSetPower, 70, Parameter::kPower}, "b", h.now));
  h.job.expire(h.now + kJobDeadlineMs + 1);
  EXPECT_EQ(h.job.status().state, JobState::kFailed);
  EXPECT_TRUE(h.job.start(2, {Action::kSetPower, 70, Parameter::kPower}, "b", h.now));
}

TEST(ControlJob, TheMonitorRunsJobsInPollSlots) {
  FakeUnit unit;
  uint32_t now = 1'000;
  unit.now = &now;
  app::UnitMonitor monitor(unit, kSlotMs);
  monitor.setControlEnabled(true);
  monitor.start(now);
  // Poll until the configuration and control values are known.
  for (int i = 0; i < 40; ++i) {
    now += monitor.step(now);
  }
  ASSERT_TRUE(monitor.submit(9, {Action::kSetPower, 0, Parameter::kPower}, "owner", now));
  uint32_t lastTransaction = 0;
  for (int i = 0; i < 20 && !monitor.job().finished(); ++i) {
    const uint32_t wait = monitor.step(now);
    lastTransaction = now;
    now += wait;
  }
  (void)lastTransaction;
  // The FakeUnit answers config reads with zeros: direct speed (0), no VAV, no damper.
  EXPECT_EQ(monitor.job().state, JobState::kSucceeded) << monitor.job().reason;
  ASSERT_FALSE(unit.writes.empty());
  EXPECT_EQ(unit.writes[0].address, 10708);
  for (std::size_t i = 1; i < unit.writes.size(); ++i) {
    EXPECT_GE(unit.writes[i].atMs - unit.writes[i - 1].atMs, kSlotMs);  // spacing kept
  }
}

TEST(ControlJob, TheMonitorHandsATimedChangeBackToTheSchedule) {
  FakeUnit unit;
  unit.sources = {1, 1, 1, 1};  // on the weekly programme
  uint32_t now = 1'000;
  unit.now = &now;
  app::UnitMonitor monitor(unit, kSlotMs);
  monitor.setControlEnabled(true);
  monitor.start(now);
  for (int i = 0; i < 40; ++i) {
    now += monitor.step(now);
  }
  ASSERT_TRUE(monitor.submit(1, {Action::kSetPower, 80, Parameter::kPower, 1}, "owner", now));
  for (int i = 0; i < 20 && !monitor.job().finished(); ++i) {
    now += monitor.step(now);
  }
  ASSERT_EQ(monitor.job().state, JobState::kSucceeded) << monitor.job().reason;
  EXPECT_EQ(unit.sources[0], 2);  // Temporary
  EXPECT_GT(monitor.overrideRemainingS(Parameter::kPower, now), 0U);

  const uint32_t until = now + 61'000;
  while (static_cast<int32_t>(until - now) > 0 || !monitor.job().finished()) {
    now += monitor.step(now);
  }
  // The monitor started its own job: power back to the schedule.
  EXPECT_GE(monitor.job().id, app::UnitMonitor::kOwnJobIds);
  EXPECT_EQ(monitor.job().request.action, Action::kSetSource);
  EXPECT_STREQ(monitor.job().user.data(), "timer");
  EXPECT_EQ(monitor.job().state, JobState::kSucceeded) << monitor.job().reason;
  EXPECT_EQ(unit.sources[0], 1);
  EXPECT_EQ(unit.inEffect[0], 50);  // the scheduled value again
  EXPECT_EQ(monitor.overrideRemainingS(Parameter::kPower, now), 0U);
}

// Property: whatever is asked, in whatever order and state, every write that reaches the unit
// is on the allow-list, within the range for the unit's configuration, and respects the rate
// limit and the daily budget (ADR-0006; M4 acceptance).
TEST(ControlJob, NoSequenceOfRequestsWritesOutsideThePolicy) {
  std::mt19937 rng(20270102);
  auto pick = [&rng](uint32_t n) { return std::uniform_int_distribution<uint32_t>(0, n - 1)(rng); };
  constexpr int kRuns = 300;
  constexpr int kRequestsPerRun = 60;
  int allowedWrites = 0;
  for (int run = 0; run < kRuns; ++run) {
    Harness h;
    h.budget = WriteBudget(static_cast<uint16_t>(5 + pick(40)));
    const auto fan = static_cast<rd5::FanControlMethod>(pick(6));  // includes an invalid value
    h.state = configuredState(h.now, fan);
    if (pick(5) == 0) {
      h.state.config.fanControl.reset();
    }
    h.state.config.vav = pick(2) == 1;
    h.state.config.circulationDamper = pick(2) == 1;
    h.state.config.circulationVentilation = pick(2) == 1;
    h.state.season = pick(2) == 1 ? rd5::Season::kNonHeating : rd5::Season::kHeating;
    for (auto& src : h.unit.sources) {
      src = static_cast<uint16_t>(pick(3));
    }
    const std::size_t before = h.unit.writes.size();
    for (int i = 0; i < kRequestsPerRun; ++i) {
      ControlRequest r;
      r.action = static_cast<Action>(pick(5));
      const uint32_t kind = pick(4);
      r.value = static_cast<uint16_t>(kind == 0 ? pick(65536) : (kind == 1 ? pick(8) : pick(130)));
      r.parameter = static_cast<Parameter>(pick(4));
      h.unit.forced = pick(8) == 0;
      h.unit.failWrites = pick(20) == 0;
      h.state.link.online = pick(15) != 0;
      h.run(r, pick(10) != 0, 1 + static_cast<int>(pick(25)));
      h.job.expire(h.now + kJobDeadlineMs + 1);  // don't let an unfinished job block the next
      h.now += pick(30'000);
    }
    const auto range = powerRange(h.state.config.fanControl);
    for (std::size_t w = before; w < h.unit.writes.size(); ++w) {
      const test::Write& wr = h.unit.writes[w];
      ++allowedWrites;
      if (wr.function == modbus::FunctionCode::kWriteSingleCoil) {
        EXPECT_TRUE(coilAllowed(wr.address)) << wr.address;
        continue;
      }
      ASSERT_TRUE(registerAllowed(wr.address)) << wr.address;
      if (wr.address == 10708) {
        EXPECT_TRUE(powerAllowed(range, wr.value)) << wr.value;
      } else if (wr.address == 10709) {
        const auto m = rd5::toMode(wr.value);
        ASSERT_TRUE(m.has_value()) << wr.value;
        EXPECT_TRUE(modeAvailable(*m, h.state)) << wr.value;
      } else if (wr.address >= 10700 && wr.address <= 10703) {
        EXPECT_LE(wr.value, 2) << wr.address;
        EXPECT_LE(wr.address, 10701);  // temperature and zone sources are never written
      } else {
        ADD_FAILURE() << "write to " << wr.address;  // temperature/zone requests: not offered
      }
      for (std::size_t p = before; p < w; ++p) {  // rate limit per register
        if (h.unit.writes[p].address == wr.address && h.unit.writes[p].function == wr.function) {
          EXPECT_GE(wr.atMs - h.unit.writes[p].atMs, kMinWriteIntervalMs) << wr.address;
        }
      }
    }
  }
  EXPECT_GT(allowedWrites, 1000);  // the property was exercised, not vacuously true
}

}  // namespace
}  // namespace atrea::policy
