// SPDX-License-Identifier: Apache-2.0
//
// Test helper: local wall-clock time from civil minutes since 1970 (what localtime_r gives the
// firmware), including the day of the week.
#pragma once

#include <cstdint>

#include "atrea/model/clock_drift.hpp"
#include "atrea/schedule/program.hpp"

namespace atrea::schedule::test {

inline LocalTime localAt(int64_t civilMinute) {
  // Howard Hinnant's civil_from_days.
  int64_t days = civilMinute / 1440;
  const int64_t minuteOfDay = civilMinute % 1440;
  const auto weekday = static_cast<uint8_t>((days + 3) % 7);  // 1970-01-01 was a Thursday
  days += 719468;
  const int64_t era = (days >= 0 ? days : days - 146096) / 146097;
  const auto doe = static_cast<unsigned>(days - era * 146097);
  const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
  const unsigned mp = (5 * doy + 2) / 153;
  const unsigned d = doy - (153 * mp + 2) / 5 + 1;
  const unsigned m = mp < 10 ? mp + 3 : mp - 9;
  const int64_t y = static_cast<int64_t>(yoe) + era * 400 + (m <= 2 ? 1 : 0);
  LocalTime t;
  t.clock = {static_cast<uint16_t>(y),
             static_cast<uint8_t>(m),
             static_cast<uint8_t>(d),
             static_cast<uint8_t>(minuteOfDay / 60),
             static_cast<uint8_t>(minuteOfDay % 60),
             0};
  t.weekday = weekday;
  return t;
}

// Civil minute of a local date and time.
inline int64_t minuteOf(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi) {
  return *model::civilSeconds({y, mo, d, h, mi, 0}) / 60;
}

}  // namespace atrea::schedule::test
