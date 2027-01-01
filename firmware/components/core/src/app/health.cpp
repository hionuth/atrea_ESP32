// SPDX-License-Identifier: Apache-2.0
#include "atrea/app/health.hpp"

#include "atrea/rd5/alarms.hpp"

namespace atrea::app {
namespace {

struct Counts {
  std::size_t offline = 0;
  bool alarm = false;
  bool warning = false;
};

void scan(const model::UnitState& unit, Counts& c) {
  if (!unit.link.online) {
    ++c.offline;
    return;  // stale alarm bits from an offline unit are not reported
  }
  for (std::size_t i = 0; i < model::kAlarmSlots; ++i) {
    if (!unit.alarms.test(i)) {
      continue;
    }
    const auto* info = rd5::findAlarm(static_cast<uint16_t>(rd5::kAlarmFirst + i));
    // Undocumented bits are treated as warnings: visible, but not alarming.
    if (info != nullptr && info->severity == rd5::Severity::kAlarm) {
      c.alarm = true;
    } else {
      c.warning = true;
    }
  }
}

}  // namespace

Indicator aggregate(const HealthInputs& in) {
  if (in.updating) {
    return Indicator::kUpdating;
  }
  if (!in.provisioned || in.units == nullptr || in.unitCount == 0) {
    return Indicator::kSetup;
  }
  Counts c;
  for (std::size_t i = 0; i < in.unitCount; ++i) {
    scan(*in.units[i], c);
  }
  if (c.alarm || c.offline == in.unitCount) {
    return Indicator::kAlarm;
  }
  if (c.warning || c.offline > 0) {
    return Indicator::kWarning;
  }
  return Indicator::kOk;
}

const char* toString(Indicator indicator) {
  switch (indicator) {
    case Indicator::kSetup:
      return "setup";
    case Indicator::kOk:
      return "ok";
    case Indicator::kWarning:
      return "warning";
    case Indicator::kAlarm:
      return "alarm";
    case Indicator::kUpdating:
      return "updating";
    case Indicator::kConfirm:
      return "confirm";
  }
  return "unknown";
}

}  // namespace atrea::app
