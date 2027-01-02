// SPDX-License-Identifier: Apache-2.0
#include "atrea/policy/override_tracker.hpp"

#include <gtest/gtest.h>

#include "fake_unit.hpp"

namespace atrea::policy {
namespace {

constexpr uint32_t kStart = 1'000'000;

JobStatus finished(Action action, uint16_t durationMin, JobState state = JobState::kSucceeded,
                   Parameter parameter = Parameter::kPower) {
  JobStatus j;
  j.id = 1;
  j.state = state;
  j.request = {action, 60, parameter, durationMin};
  j.finishedMs = kStart;
  return j;
}

model::UnitState withPowerSource(rd5::ControlSource s) {
  auto state = test::configuredState(kStart);
  state.control.sources[0] = s;
  return state;
}

TEST(OverrideTracker, HandsBackToTheScheduleWhenTheTimeIsUp) {
  OverrideTracker t;
  t.onJobFinished(finished(Action::kSetPower, 30));
  const auto temporary = withPowerSource(rd5::ControlSource::kTemporary);
  EXPECT_EQ(t.remainingS(Parameter::kPower, kStart), 1800U);
  EXPECT_FALSE(t.due(temporary, kStart + 29 * 60'000).has_value());
  const auto request = t.due(temporary, kStart + 30 * 60'000);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->action, Action::kSetSource);
  EXPECT_EQ(request->parameter, Parameter::kPower);
  EXPECT_EQ(request->value, 1);                                      // Schedule
  EXPECT_FALSE(t.due(temporary, kStart + 31 * 60'000).has_value());  // asked once
  EXPECT_EQ(t.remainingS(Parameter::kPower, kStart + 31 * 60'000), 0U);
}

TEST(OverrideTracker, TheUnitsNextStepEndsItWithoutAWrite) {
  OverrideTracker t;
  t.onJobFinished(finished(Action::kSetMode, 60, JobState::kSucceeded));
  auto state = test::configuredState(kStart);
  state.control.sources[1] = rd5::ControlSource::kTemporary;
  EXPECT_FALSE(t.due(state, kStart + 60'000).has_value());
  state.control.sources[1] = rd5::ControlSource::kSchedule;  // the programme moved on
  EXPECT_FALSE(t.due(state, kStart + 120'000).has_value());
  EXPECT_EQ(t.remainingS(Parameter::kMode, kStart + 120'000), 0U);  // timer dropped
  state.control.sources[1] = rd5::ControlSource::kTemporary;        // a later, untimed change
  EXPECT_FALSE(t.due(state, kStart + 61 * 60'000).has_value());
}

TEST(OverrideTracker, OtherChangesCancelAndFailuresKeepTheTimer) {
  OverrideTracker t;
  t.onJobFinished(finished(Action::kSetPower, 60));
  t.onJobFinished(finished(Action::kSetPower, 0, JobState::kFailed));  // failed: timer stays
  EXPECT_GT(t.remainingS(Parameter::kPower, kStart), 0U);
  t.onJobFinished(finished(Action::kSetSource, 0, JobState::kSucceeded, Parameter::kPower));
  EXPECT_EQ(t.remainingS(Parameter::kPower, kStart), 0U);  // resume or manual cancels it
  t.onJobFinished(finished(Action::kSetPower, 60));
  t.onJobFinished(finished(Action::kSetPower, 0));  // an untimed change replaces it
  EXPECT_EQ(t.remainingS(Parameter::kPower, kStart), 0U);
  t.onJobFinished(finished(Action::kResetFilter, 0));  // unrelated
  EXPECT_FALSE(t.due(withPowerSource(rd5::ControlSource::kTemporary), kStart + 1).has_value());
}

TEST(OverrideTracker, DurationIsCappedAndNotTemporaryMeansNoWrite) {
  OverrideTracker t;
  t.onJobFinished(finished(Action::kSetPower, 60'000));
  EXPECT_EQ(t.remainingS(Parameter::kPower, kStart), kMaxOverrideMin * 60U);
  OverrideTracker manual;
  manual.onJobFinished(finished(Action::kSetPower, 1));
  // The unit never showed Temporary (it was on Manual): the time passes without a write.
  EXPECT_FALSE(
      manual.due(withPowerSource(rd5::ControlSource::kManual), kStart + 60'000).has_value());
}

}  // namespace
}  // namespace atrea::policy
