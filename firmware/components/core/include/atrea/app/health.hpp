// SPDX-License-Identifier: Apache-2.0
//
// Aggregate health of all units, shown on the status LED (docs/03-firmware-design.md).
#pragma once

#include <cstddef>
#include <cstdint>

#include "atrea/model/unit_state.hpp"

namespace atrea::app {

enum class Indicator : uint8_t {
  kSetup,     // not provisioned yet (blue, breathing)
  kOk,        // all units online, no alarms or warnings (green)
  kWarning,   // a warning on any unit, or some units offline (yellow)
  kAlarm,     // an alarm on any unit, or every unit offline (red, blinking)
  kUpdating,  // firmware update in progress (purple)
  kConfirm,   // setup waiting for the button press (white, fast blink)
};

struct HealthInputs {
  bool provisioned = false;
  bool updating = false;
  const model::UnitState* const* units = nullptr;
  std::size_t unitCount = 0;
};

[[nodiscard]] Indicator aggregate(const HealthInputs& in);
[[nodiscard]] const char* toString(Indicator indicator);

}  // namespace atrea::app
