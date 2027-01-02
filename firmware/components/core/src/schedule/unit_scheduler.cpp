// SPDX-License-Identifier: Apache-2.0
#include "atrea/schedule/unit_scheduler.hpp"

#include <cstring>

namespace atrea::schedule {
namespace {

int32_t diff(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b); }

bool isScheduler(const policy::JobStatus& job) {
  return std::string_view(job.user.data()) == kSchedulerUser;
}

}  // namespace

void UnitScheduler::reset() {
  queued_ = 0;
  appliedKey_.reset();
  writtenPower_.reset();
  writtenMode_.reset();
  applying_ = false;
  override_ = Override::kNone;
  overrideUntilMs_.reset();
  retryAtMs_.reset();
}

void UnitScheduler::queue(const policy::ControlRequest& r) {
  if (queued_ < queue_.size()) {
    queue_.at(queued_++) = r;
  }
}

std::optional<ActivePoint> UnitScheduler::pointInForce(const Inputs& in) {
  const UnitSchedule& unit = in.config->units.at(in.unit);
  const model::UnitState& s = *in.state;
  // Wait for the control values and the configuration the write policy checks against: a write
  // refused as "configuration not read yet" would otherwise wait for the next switch point
  // (found on the device after a restart).
  const bool ready = s.hasData(poll::BatchId::kControl) && s.hasData(poll::BatchId::kConfig) &&
                     s.hasData(poll::BatchId::kCoilConfig) &&
                     s.hasData(poll::BatchId::kCirculationDamper);
  if (!in.clockSynced || !s.link.online || !ready) {
    return std::nullopt;  // hold the last values (docs/05 "Failure behaviour")
  }
  const auto season = seasonFor(*in.config, s.season, in.now.clock);
  if (!season) {
    return std::nullopt;
  }
  return activePoint(unit.programs.at(static_cast<std::size_t>(*season)), in.now);
}

void UnitScheduler::startPoint(const ActivePoint& active, const model::UnitState& s) {
  appliedKey_ = active.startMinute;
  override_ = Override::kNone;
  overrideUntilMs_.reset();
  queued_ = 0;
  // Take control where the unit runs its own programme or a temporary change, then apply.
  if (s.control.sources.at(0) != rd5::ControlSource::kManual) {
    queue({policy::Action::kSetSource, 0, policy::Parameter::kPower, 0});
  }
  if (s.control.sources.at(1) != rd5::ControlSource::kManual) {
    queue({policy::Action::kSetSource, 0, policy::Parameter::kMode, 0});
  }
  queue({policy::Action::kSetPower, active.point.power, policy::Parameter::kPower, 0});
  queue({policy::Action::kSetMode, static_cast<uint16_t>(active.point.mode),
         policy::Parameter::kPower, 0});
  applying_ = true;
}

void UnitScheduler::noticeExternalChange(const model::UnitState& s) {
  if (applying_ || override_ != Override::kNone || !writtenPower_ || !writtenMode_) {
    return;
  }
  const bool changed = s.control.power != *writtenPower_ ||
                       static_cast<uint16_t>(s.control.mode) != *writtenMode_ ||
                       s.control.sources.at(0) != rd5::ControlSource::kManual ||
                       s.control.sources.at(1) != rd5::ControlSource::kManual;
  if (changed) {
    override_ = Override::kExternal;  // left alone until the next switch point
  }
}

std::optional<policy::ControlRequest> UnitScheduler::tick(const Inputs& in) {
  lastNowMs_ = in.nowMs;
  if (!in.controllerMode || !in.config->units.at(in.unit).enabled) {
    reset();
    return std::nullopt;
  }
  const auto active = pointInForce(in);
  if (!active) {
    return std::nullopt;
  }
  if (retryAtMs_ && diff(in.nowMs, *retryAtMs_) >= 0) {
    retryAtMs_.reset();
    appliedKey_.reset();  // try the current point again
  }
  // Later than the point last applied. When the clocks go back an hour, the points of the
  // repeated hour are older than what was applied, so they don't apply a second time.
  const bool newPoint = !appliedKey_ || active->startMinute > *appliedKey_;
  const bool overrideEnded = overrideUntilMs_ && diff(in.nowMs, *overrideUntilMs_) >= 0;
  if ((newPoint && !retryAtMs_) || overrideEnded) {
    startPoint(*active, *in.state);
  }
  if (in.jobIdle && queued_ > 0) {
    const policy::ControlRequest next = queue_.front();
    for (std::size_t i = 1; i < queued_; ++i) {
      queue_.at(i - 1) = queue_.at(i);
    }
    --queued_;
    return next;
  }
  if (in.jobIdle) {
    applying_ = false;
  }
  noticeExternalChange(*in.state);
  return std::nullopt;
}

void UnitScheduler::onJobFinished(const policy::JobStatus& job) {
  const policy::ControlRequest& r = job.request;
  const bool value = r.action == policy::Action::kSetPower || r.action == policy::Action::kSetMode;
  if (isScheduler(job)) {
    if (job.state == policy::JobState::kSucceeded) {
      if (r.action == policy::Action::kSetPower) {
        writtenPower_ = r.value;
      } else if (r.action == policy::Action::kSetMode) {
        writtenMode_ = r.value;
      }
    } else {
      queued_ = 0;
      applying_ = false;
      // The unit didn't answer or confirm: try again in a minute. Refused by the policy (a mode
      // the unit doesn't offer, control off, budget): wait for the next switch point instead of
      // repeating the refusal every minute.
      if (job.state == policy::JobState::kFailed) {
        retryAtMs_ = job.finishedMs + kRetryAfterMs;
      }
    }
    return;
  }
  if (value && job.state == policy::JobState::kSucceeded) {
    override_ = Override::kApp;
    overrideUntilMs_.reset();
    if (r.durationMin > 0) {
      overrideUntilMs_ = job.finishedMs + static_cast<uint32_t>(r.durationMin) * 60'000U;
    }
    queued_ = 0;
    applying_ = false;
  }
}

UnitScheduler::Status UnitScheduler::status(const Inputs& in) const {
  Status st;
  const UnitSchedule& unit = in.config->units.at(in.unit);
  if (!in.controllerMode || !unit.enabled) {
    return st;
  }
  if (!in.clockSynced) {
    st.waiting = "the clock isn't synced yet";
    return st;
  }
  st.season = seasonFor(*in.config, in.state->season, in.now.clock);
  if (!st.season) {
    st.waiting = "the season isn't known yet";
    return st;
  }
  const WeekProgram& prog = unit.programs.at(static_cast<std::size_t>(*st.season));
  st.active = activePoint(prog, in.now);
  st.next = nextPoint(prog, in.now);
  if (!st.active) {
    st.waiting = "the programme for this season is empty";
    return st;
  }
  if (!in.state->link.online) {
    st.waiting = "the unit is offline";
    return st;
  }
  st.running = true;
  st.override = override_;
  if (overrideUntilMs_ && diff(*overrideUntilMs_, in.nowMs) > 0) {
    st.overrideRemainingS =
        (static_cast<uint32_t>(diff(*overrideUntilMs_, in.nowMs)) + 999U) / 1000U;
  }
  return st;
}

}  // namespace atrea::schedule
