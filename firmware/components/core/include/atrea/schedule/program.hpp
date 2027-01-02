// SPDX-License-Identifier: Apache-2.0
//
// Mode A weekly programmes (docs/05-scheduling.md#mode-a--esp32-runs-the-schedule, M6): for each
// unit, one programme for the heating season and one for the non-heating season, each with up to
// 8 switch points a day. Times are local wall-clock time, so daylight-saving changes need no
// special handling: a switch point in a skipped hour applies when the clock jumps past it.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "atrea/model/unit_state.hpp"
#include "atrea/rd5/registers.hpp"

namespace atrea::schedule {

inline constexpr std::size_t kMaxPointsPerDay = 8;
inline constexpr std::size_t kUnitCount = 2;

struct SwitchPoint {
  uint16_t minute = 0;  // of the day, 0-1439
  uint16_t power = 0;   // as H10708 (validated against the unit's range when written)
  rd5::Mode mode = rd5::Mode::kVentilation;
};

struct DayProgram {
  std::array<SwitchPoint, kMaxPointsPerDay> points{};
  uint8_t count = 0;  // points[0..count) in increasing minute order
};

struct WeekProgram {
  std::array<DayProgram, 7> days{};  // Monday .. Sunday
  [[nodiscard]] bool empty() const;
};

enum class SeasonSource : uint8_t { kUnit = 0, kManual = 1, kDates = 2 };

struct UnitSchedule {
  bool enabled = false;
  std::array<WeekProgram, 2> programs{};  // indexed by rd5::Season: heating, non-heating
};

struct ScheduleConfig {
  SeasonSource seasonSource = SeasonSource::kUnit;
  rd5::Season manualSeason = rd5::Season::kHeating;
  uint16_t heatingFrom = 1001;  // MMDD: heating season from 1 October ...
  uint16_t heatingTo = 430;     // ... to 30 April (inclusive; may wrap the year end)
  std::array<UnitSchedule, kUnitCount> units{};

  /// Versioned binary form for NVS. Returns bytes written (0 if `capacity` is too small).
  std::size_t serialize(uint8_t* out, std::size_t capacity) const;
  /// Replaces the config with a serialized form; false (unchanged) if it isn't valid.
  bool deserialize(const uint8_t* data, std::size_t size);
  static constexpr std::size_t kSerializedMax =
      8 + kUnitCount * (1 + std::size_t{14} * (1 + kMaxPointsPerDay * 4));
};

/// Local wall-clock time with the day of the week.
struct LocalTime {
  model::Clock clock;
  uint8_t weekday = 0;  // 0 = Monday .. 6 = Sunday
};

/// The season to use: the unit's own, the admin's choice, or by date. nullopt if unknown.
[[nodiscard]] std::optional<rd5::Season> seasonFor(const ScheduleConfig& config,
                                                   const std::optional<rd5::Season>& unitSeason,
                                                   const model::Clock& local);

struct ActivePoint {
  SwitchPoint point;
  int64_t startMinute = 0;  // local civil minutes since 1970 when this point began
  uint8_t weekday = 0;      // day the point belongs to
};

/// The switch point in force now: the latest one at or before now, carrying over from earlier
/// days (up to a week back). nullopt if the programme is empty or the time invalid.
[[nodiscard]] std::optional<ActivePoint> activePoint(const WeekProgram& program,
                                                     const LocalTime& now);

/// The next switch point after now (within a week). nullopt if the programme is empty.
[[nodiscard]] std::optional<ActivePoint> nextPoint(const WeekProgram& program,
                                                   const LocalTime& now);

/// Checks a day: at most 8 points, minutes 0-1439, strictly increasing.
[[nodiscard]] bool validDay(const DayProgram& day);

}  // namespace atrea::schedule
