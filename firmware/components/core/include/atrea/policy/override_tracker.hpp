// SPDX-License-Identifier: Apache-2.0
//
// Timed temporary changes in Mode B1 (docs/05-scheduling.md#b1-available-from-phase-3, M5).
// The unit ends a temporary change by itself at its schedule's next step; for a timed change
// ("for 1 hour") the controller also remembers when to hand the parameter back to the schedule,
// and asks for that when the time comes. Kept in RAM: after a restart the unit's own rule applies.
#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "atrea/model/unit_state.hpp"
#include "atrea/policy/control_job.hpp"

namespace atrea::policy {

inline constexpr uint16_t kMaxOverrideMin = 12 * 60;

class OverrideTracker {
 public:
  /// A job finished: a successful timed power or mode change starts its timer; any other change
  /// of that parameter (resume, manual, untimed change) cancels it.
  void onJobFinished(const JobStatus& job);

  /// Checks the timers against the unit's state. Returns the request that hands a parameter back
  /// to the schedule when its time is up and it still runs a temporary change. A timer whose
  /// parameter left the temporary state by itself (the unit's next step, a change elsewhere) is
  /// dropped without writing anything.
  [[nodiscard]] std::optional<ControlRequest> due(const model::UnitState& state, uint32_t nowMs);

  /// Seconds until the parameter is handed back (0 = no timer).
  [[nodiscard]] uint32_t remainingS(Parameter parameter, uint32_t nowMs) const;

 private:
  struct Timer {
    bool active = false;
    bool seenTemporary = false;  // the unit reported Temporary since the timer started
    uint32_t untilMs = 0;
  };
  std::array<Timer, 2> timers_{};  // power, mode
};

}  // namespace atrea::policy
