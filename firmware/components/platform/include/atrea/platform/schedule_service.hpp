// SPDX-License-Identifier: Apache-2.0
//
// Mode A (M6): the stored programmes, what each unit's scheduler reports, and handing control
// back to the units' own programmes when the controller stops running them.
#pragma once

#include <cstddef>
#include <cstdint>

#include "atrea/schedule/program.hpp"
#include "atrea/schedule/unit_scheduler.hpp"
#include "atrea/webapi/api.hpp"

namespace atrea::platform {

/// Loads the programmes and pending hand-backs from NVS. `controllerMode`: schedule_mode is
/// "controller". Call before the unit tasks and the web server start.
void initSchedule(bool controllerMode);

[[nodiscard]] bool controllerMode();
[[nodiscard]] webapi::ScheduleHandler& scheduleHandler();

/// Whether the controller runs this unit's programme (Mode A and the unit's programme on).
[[nodiscard]] bool controllerRunsUnit(std::size_t unit);

/// Settings are being saved with a new schedule mode: leaving Mode A marks every unit whose
/// programme ran for a hand-back to its own schedule (done after the restart).
void scheduleModeChanging(bool fromController, bool toController);

// ----- for the unit tasks ------------------------------------------------------------------

/// Increments whenever the programmes change.
[[nodiscard]] uint32_t scheduleVersion();
void copySchedule(schedule::ScheduleConfig& out);
void publishScheduleStatus(std::size_t unit, const schedule::UnitScheduler::Status& status);

[[nodiscard]] bool handBackPending(std::size_t unit);
void handBackDone(std::size_t unit);

}  // namespace atrea::platform
