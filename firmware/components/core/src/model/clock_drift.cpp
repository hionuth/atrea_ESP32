// SPDX-License-Identifier: Apache-2.0
#include "atrea/model/clock_drift.hpp"

namespace atrea::model {
namespace {

// Howard Hinnant's days_from_civil: days since 1970-01-01 in the proleptic Gregorian calendar.
int64_t daysFromCivil(int64_t y, unsigned m, unsigned d) {
  y -= m <= 2 ? 1 : 0;
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const auto yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? static_cast<unsigned>(-3) : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int64_t>(doe) - 719468;
}

bool leap(unsigned y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

}  // namespace

std::optional<int64_t> civilSeconds(const Clock& c) {
  static constexpr unsigned kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};  // NOLINT
  if (c.year < 2000 || c.month < 1 || c.month > 12 || c.day < 1 || c.hour > 23 || c.minute > 59 ||
      c.second > 59) {
    return std::nullopt;
  }
  const unsigned maxDay = kDays[c.month - 1] + (c.month == 2 && leap(c.year) ? 1U : 0U);  // NOLINT
  if (c.day > maxDay) {
    return std::nullopt;
  }
  return daysFromCivil(c.year, c.month, c.day) * 86400 + int64_t{c.hour} * 3600 +
         int64_t{c.minute} * 60 + c.second;
}

std::optional<int32_t> clockDriftS(const Clock& unit, uint32_t unitClockAgeS, const Clock& local) {
  const auto u = civilSeconds(unit);
  const auto l = civilSeconds(local);
  if (!u || !l) {
    return std::nullopt;
  }
  const int64_t drift = *u + unitClockAgeS - *l;
  if (drift > INT32_MAX || drift < INT32_MIN) {
    return std::nullopt;
  }
  return static_cast<int32_t>(drift);
}

}  // namespace atrea::model
