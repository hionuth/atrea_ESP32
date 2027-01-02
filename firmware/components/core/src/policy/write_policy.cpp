// SPDX-License-Identifier: Apache-2.0
#include "atrea/policy/write_policy.hpp"

#include <algorithm>

namespace atrea::policy {
namespace {

constexpr uint16_t kCoilResetAlarms = 10005;
constexpr uint16_t kCoilResetFilter = 10007;

int32_t diff(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b); }

bool configKnown(const model::UnitState& s) {
  return s.hasData(poll::BatchId::kConfig) && s.hasData(poll::BatchId::kCoilConfig) &&
         s.hasData(poll::BatchId::kCirculationDamper);
}

bool controlFresh(const model::UnitState& s, uint32_t nowMs) {
  const auto at = s.updatedAtMs.at(poll::index(poll::BatchId::kControl));
  return at.has_value() && diff(nowMs, *at) <= static_cast<int32_t>(kMaxControlAgeMs);
}

}  // namespace

const char* toString(Verdict v) {
  switch (v) {
    case Verdict::kAllowed:
      return "allowed";
    case Verdict::kNoOp:
      return "already set";
    case Verdict::kControlDisabled:
      return "control is switched off (Settings → Ventilation units → Allow control)";
    case Verdict::kUnitOffline:
      return "the unit is offline";
    case Verdict::kConfigUnknown:
      return "the unit's configuration hasn't been read yet; try again in a minute";
    case Verdict::kStale:
      return "the unit's values are out of date; try again when it answers";
    case Verdict::kPowerReadOnly:
      return "this unit's power is set by its external inputs, not over Modbus";
    case Verdict::kPowerOutOfRange:
      return "this power value isn't allowed for the unit's fan control";
    case Verdict::kModeUnavailable:
      return "this mode isn't available on this unit";
    case Verdict::kSourceInvalid:
      return "the control source must be manual or schedule";
    case Verdict::kRateLimited:
      return "this setting was changed less than 10 seconds ago; wait a moment";
    case Verdict::kBudgetExhausted:
      return "the daily limit of changes for this unit is used up";
  }
  return "refused";
}

PowerRange powerRange(std::optional<rd5::FanControlMethod> method) {
  if (!method) {
    return {};
  }
  switch (*method) {
    case rd5::FanControlMethod::kDirectSpeed:
      return {PowerRange::Kind::kPercent, 12, 100, true};
    case rd5::FanControlMethod::kConstantFlow:
      return {PowerRange::Kind::kPercent, 1, 100, true};
    case rd5::FanControlMethod::kConstantPressure:
      return {PowerRange::Kind::kLevels, 1, 2, true};
    case rd5::FanControlMethod::kExternal:
    case rd5::FanControlMethod::kConstantFlowR5:  // enumerated values, not documented for ECV5
      return {};
  }
  return {};
}

bool powerAllowed(const PowerRange& range, uint16_t value) {
  if (range.kind == PowerRange::Kind::kReadOnly) {
    return false;
  }
  if (value == 0) {
    return range.offAllowed;
  }
  return value >= range.min && value <= range.max;
}

bool modeAvailable(rd5::Mode mode, const model::UnitState& s) {
  const bool vav = s.config.vav;
  switch (mode) {
    case rd5::Mode::kOff:
    case rd5::Mode::kVentilation:
      return true;
    case rd5::Mode::kAutomatic:
    case rd5::Mode::kDisbalance:
    case rd5::Mode::kOverpressure:
      return !vav;
    case rd5::Mode::kCirculationVentilation:
      return !vav && s.config.circulationVentilation;
    case rd5::Mode::kCirculation:
      return !vav && s.config.circulationDamper;
    case rd5::Mode::kNightPrecooling:
      return s.season.has_value() && *s.season == rd5::Season::kNonHeating;
  }
  return false;
}

bool registerAllowed(uint16_t address) {
  return (address >= rd5::kControlSourceBase && address < rd5::kControlSourceBase + 4) ||
         (address >= rd5::kRequestBase && address < rd5::kRequestBase + 4);
}

bool coilAllowed(uint16_t address) {
  return address == kCoilResetAlarms || address == kCoilResetFilter;
}

uint16_t targetAddress(const ControlRequest& r) {
  switch (r.action) {
    case Action::kSetPower:
      return rd5::kRequestBase;
    case Action::kSetMode:
      return rd5::kRequestBase + 1;
    case Action::kSetSource:
      return static_cast<uint16_t>(rd5::kControlSourceBase + static_cast<uint16_t>(r.parameter));
    case Action::kResetFilter:
      return kCoilResetFilter;
    case Action::kResetAlarms:
      return kCoilResetAlarms;
  }
  return 0;
}

bool WriteBudget::registerReady(uint16_t address, uint32_t nowMs) const {
  return std::none_of(last_.begin(), last_.end(), [&](const Last& l) {
    return l.used && l.address == address &&
           diff(nowMs, l.atMs) < static_cast<int32_t>(kMinWriteIntervalMs);
  });
}

uint16_t WriteBudget::usedToday(uint32_t nowMs) const {
  if (!windowStarted_ || diff(nowMs, windowStartMs_) >= static_cast<int32_t>(kBudgetWindowMs)) {
    return 0;
  }
  return count_;
}

bool WriteBudget::budgetLeft(uint32_t nowMs) const { return usedToday(nowMs) < daily_; }

void WriteBudget::record(uint16_t address, uint32_t nowMs) {
  if (!windowStarted_ || diff(nowMs, windowStartMs_) >= static_cast<int32_t>(kBudgetWindowMs)) {
    windowStarted_ = true;
    windowStartMs_ = nowMs;
    count_ = 0;
  }
  ++count_;
  Last* slot = nullptr;
  for (Last& l : last_) {
    if (l.used && l.address == address) {
      slot = &l;
      break;
    }
    if (!l.used && slot == nullptr) {
      slot = &l;
    }
  }
  if (slot != nullptr) {
    *slot = {address, nowMs, true};
  }
}

namespace {

// The value checks of one request against the unit's configuration and current values.
Verdict checkValue(const ControlRequest& r, const model::UnitState& s) {
  switch (r.action) {
    case Action::kSetPower: {
      const PowerRange range = powerRange(s.config.fanControl);
      if (range.kind == PowerRange::Kind::kReadOnly) {
        return Verdict::kPowerReadOnly;
      }
      if (!powerAllowed(range, r.value)) {
        return Verdict::kPowerOutOfRange;
      }
      return s.control.power == r.value ? Verdict::kNoOp : Verdict::kAllowed;
    }
    case Action::kSetMode: {
      const auto mode = rd5::toMode(r.value);
      if (!mode || !modeAvailable(*mode, s)) {
        return Verdict::kModeUnavailable;
      }
      return s.control.mode == *mode ? Verdict::kNoOp : Verdict::kAllowed;
    }
    case Action::kSetSource: {
      if (r.value > 1 || r.parameter > Parameter::kMode) {  // Temporary is set by the job only
        return Verdict::kSourceInvalid;
      }
      const auto current = s.control.sources.at(static_cast<std::size_t>(r.parameter));
      return static_cast<uint16_t>(current) == r.value ? Verdict::kNoOp : Verdict::kAllowed;
    }
    case Action::kResetFilter:
    case Action::kResetAlarms:
      return Verdict::kAllowed;
  }
  return Verdict::kSourceInvalid;
}

}  // namespace

Verdict check(const ControlRequest& r, const PolicyInputs& in) {
  if (!in.controlEnabled) {
    return Verdict::kControlDisabled;
  }
  const model::UnitState& s = *in.state;
  if (!s.link.online) {
    return Verdict::kUnitOffline;
  }
  if (!configKnown(s)) {
    return Verdict::kConfigUnknown;
  }
  const bool isCoil = r.action == Action::kResetFilter || r.action == Action::kResetAlarms;
  if (!isCoil && !controlFresh(s, in.nowMs)) {
    return Verdict::kStale;
  }
  const Verdict v = checkValue(r, s);
  if (v != Verdict::kAllowed || in.budget == nullptr) {
    return v;
  }
  if (!in.budget->budgetLeft(in.nowMs)) {
    return Verdict::kBudgetExhausted;
  }
  if (!in.budget->registerReady(targetAddress(r), in.nowMs)) {
    return Verdict::kRateLimited;
  }
  return Verdict::kAllowed;
}

}  // namespace atrea::policy
