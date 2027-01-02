// SPDX-License-Identifier: Apache-2.0
//
// How far the unit's clock is off (M5). In Mode B the unit's own clock decides when its weekly
// programme switches, so a drifting clock moves every switch point.
#pragma once

#include <cstdint>
#include <optional>

#include "atrea/model/unit_state.hpp"

namespace atrea::model {

/// Seconds since 1970-01-01 for a calendar time (no time zone: both sides are local time).
/// nullopt if the date isn't valid.
[[nodiscard]] std::optional<int64_t> civilSeconds(const Clock& c);

/// Unit clock minus the controller's local time, in seconds. `unitClockAgeS` is how long ago the
/// unit's clock was read (it kept running since). nullopt if either time is invalid.
[[nodiscard]] std::optional<int32_t> clockDriftS(const Clock& unit, uint32_t unitClockAgeS,
                                                 const Clock& local);

inline constexpr int32_t kClockDriftWarnS = 120;

}  // namespace atrea::model
