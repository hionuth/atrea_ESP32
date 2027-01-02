// SPDX-License-Identifier: Apache-2.0
#include "atrea/policy/override_tracker.hpp"

namespace atrea::policy {
namespace {

int32_t diff(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b); }

std::optional<Parameter> parameterOf(const ControlRequest& r) {
  switch (r.action) {
    case Action::kSetPower:
      return Parameter::kPower;
    case Action::kSetMode:
      return Parameter::kMode;
    case Action::kSetSource:
      return r.parameter;
    case Action::kResetFilter:
    case Action::kResetAlarms:
      break;
  }
  return std::nullopt;
}

}  // namespace

void OverrideTracker::onJobFinished(const JobStatus& job) {
  const auto param = parameterOf(job.request);
  if (!param || *param > Parameter::kMode || job.state != JobState::kSucceeded) {
    return;  // a refused or failed change leaves any timer as it was
  }
  Timer& t = timers_.at(static_cast<std::size_t>(*param));
  const bool timed = job.request.action != Action::kSetSource && job.request.durationMin > 0;
  if (!timed) {
    t = Timer{};
    return;
  }
  const uint16_t minutes =
      job.request.durationMin < kMaxOverrideMin ? job.request.durationMin : kMaxOverrideMin;
  t = Timer{true, false, job.finishedMs + static_cast<uint32_t>(minutes) * 60'000U};
}

std::optional<ControlRequest> OverrideTracker::due(const model::UnitState& state, uint32_t nowMs) {
  for (std::size_t i = 0; i < timers_.size(); ++i) {
    Timer& t = timers_.at(i);
    if (!t.active) {
      continue;
    }
    const bool temporary = state.control.sources.at(i) == rd5::ControlSource::kTemporary;
    if (temporary) {
      t.seenTemporary = true;
    } else if (t.seenTemporary) {
      t = Timer{};  // ended by the unit's schedule or a change from another interface
      continue;
    }
    if (diff(nowMs, t.untilMs) >= 0) {
      t = Timer{};
      if (temporary) {
        return ControlRequest{Action::kSetSource, 1, i == 0 ? Parameter::kPower : Parameter::kMode,
                              0};
      }
    }
  }
  return std::nullopt;
}

uint32_t OverrideTracker::remainingS(Parameter parameter, uint32_t nowMs) const {
  const Timer& t = timers_.at(static_cast<std::size_t>(parameter));
  if (!t.active || diff(t.untilMs, nowMs) <= 0) {
    return 0;
  }
  return (static_cast<uint32_t>(diff(t.untilMs, nowMs)) + 999U) / 1000U;  // round up
}

}  // namespace atrea::policy
