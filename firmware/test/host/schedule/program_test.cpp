// SPDX-License-Identifier: Apache-2.0
#include "atrea/schedule/program.hpp"

#include <gtest/gtest.h>

#include <vector>

#include "atrea/model/clock_drift.hpp"
#include "local_time.hpp"

namespace atrea::schedule {
namespace {

using test::localAt;
using test::minuteOf;

void add(DayProgram& d, uint16_t hour, uint16_t minute, uint16_t power,
         rd5::Mode mode = rd5::Mode::kVentilation) {
  d.points.at(d.count++) = {static_cast<uint16_t>(hour * 60 + minute), power, mode};
}

WeekProgram workWeek() {
  WeekProgram w;
  for (int day = 0; day < 5; ++day) {  // Monday-Friday
    add(w.days.at(day), 6, 30, 50);
    add(w.days.at(day), 8, 0, 20);
    add(w.days.at(day), 17, 0, 50);
    add(w.days.at(day), 22, 0, 25);
  }
  add(w.days.at(5), 9, 0, 45);  // Saturday; Sunday empty: Saturday's point carries over
  return w;
}

TEST(Program, LocalTimeHelperKnowsTheWeekday) {
  EXPECT_EQ(localAt(minuteOf(2027, 1, 4, 12, 0)).weekday, 0);  // Monday
  EXPECT_EQ(localAt(minuteOf(2027, 1, 10, 0, 0)).weekday, 6);  // Sunday
  const LocalTime t = localAt(minuteOf(2028, 2, 29, 23, 59));
  EXPECT_EQ(t.clock.month, 2);
  EXPECT_EQ(t.clock.day, 29);
  EXPECT_EQ(t.clock.minute, 59);
}

TEST(Program, ActivePointIsTheLatestAtOrBeforeNow) {
  const WeekProgram w = workWeek();
  auto at = [&w](uint8_t day, uint8_t h, uint8_t m) {
    return activePoint(w, localAt(minuteOf(2027, 1, static_cast<uint8_t>(4 + day), h, m)));
  };
  EXPECT_EQ(at(0, 7, 0)->point.power, 50);
  EXPECT_EQ(at(0, 8, 0)->point.power, 20);  // exactly at a switch point
  EXPECT_EQ(at(0, 23, 0)->point.power, 25);
  EXPECT_EQ(at(1, 5, 0)->point.power, 25);  // Tuesday before 06:30: Monday 22:00 carries over
  EXPECT_EQ(at(1, 5, 0)->weekday, 0);
  EXPECT_EQ(at(6, 12, 0)->point.power, 45);  // Sunday: Saturday's point
  EXPECT_EQ(at(0, 3, 0)->point.power, 45);   // Monday night: still Saturday's
  EXPECT_EQ(at(0, 8, 0)->startMinute, minuteOf(2027, 1, 4, 8, 0));
  EXPECT_FALSE(activePoint(WeekProgram{}, localAt(minuteOf(2027, 1, 4, 8, 0))).has_value());
}

TEST(Program, NextPoint) {
  const WeekProgram w = workWeek();
  const auto next = nextPoint(w, localAt(minuteOf(2027, 1, 8, 23, 0)));  // Friday 23:00
  ASSERT_TRUE(next.has_value());
  EXPECT_EQ(next->weekday, 5);  // Saturday 09:00
  EXPECT_EQ(next->startMinute, minuteOf(2027, 1, 9, 9, 0));
}

TEST(Program, SeasonFromTheUnitManualOrDates) {
  ScheduleConfig c;
  const model::Clock january{2027, 1, 15, 12, 0, 0};
  const model::Clock june{2027, 6, 15, 12, 0, 0};
  EXPECT_EQ(seasonFor(c, rd5::Season::kNonHeating, january), rd5::Season::kNonHeating);
  EXPECT_FALSE(seasonFor(c, std::nullopt, january).has_value());
  c.seasonSource = SeasonSource::kManual;
  c.manualSeason = rd5::Season::kNonHeating;
  EXPECT_EQ(seasonFor(c, rd5::Season::kHeating, january), rd5::Season::kNonHeating);
  c.seasonSource = SeasonSource::kDates;  // 1 Oct - 30 Apr, across the year end
  EXPECT_EQ(seasonFor(c, std::nullopt, january), rd5::Season::kHeating);
  EXPECT_EQ(seasonFor(c, std::nullopt, june), rd5::Season::kNonHeating);
  EXPECT_EQ(seasonFor(c, std::nullopt, {2027, 4, 30, 0, 0, 0}), rd5::Season::kHeating);
  EXPECT_EQ(seasonFor(c, std::nullopt, {2027, 5, 1, 0, 0, 0}), rd5::Season::kNonHeating);
  c.heatingFrom = 1101;  // a range within one year
  c.heatingTo = 1231;
  EXPECT_EQ(seasonFor(c, std::nullopt, january), rd5::Season::kNonHeating);
}

TEST(Program, DaysMustBeOrderedAndInRange) {
  DayProgram d;
  add(d, 6, 0, 50);
  add(d, 8, 0, 20);
  EXPECT_TRUE(validDay(d));
  d.points.at(1).minute = 360;  // same as the first
  EXPECT_FALSE(validDay(d));
  d.points.at(1).minute = 1440;
  EXPECT_FALSE(validDay(d));
}

TEST(Program, SurvivesARoundTripThroughStorage) {
  ScheduleConfig c;
  c.seasonSource = SeasonSource::kDates;
  c.heatingFrom = 1015;
  c.units.at(0).enabled = true;
  c.units.at(0).programs.at(0) = workWeek();
  c.units.at(1).programs.at(1).days.at(3).points.at(0) = {600, 2, rd5::Mode::kOff};
  c.units.at(1).programs.at(1).days.at(3).count = 1;
  std::vector<uint8_t> blob(ScheduleConfig::kSerializedMax);
  const std::size_t n = c.serialize(blob.data(), blob.size());
  ASSERT_GT(n, 0U);
  ScheduleConfig loaded;
  ASSERT_TRUE(loaded.deserialize(blob.data(), n));
  EXPECT_EQ(loaded.seasonSource, SeasonSource::kDates);
  EXPECT_EQ(loaded.heatingFrom, 1015);
  EXPECT_TRUE(loaded.units.at(0).enabled);
  EXPECT_EQ(loaded.units.at(0).programs.at(0).days.at(4).points.at(3).power, 25);
  EXPECT_EQ(loaded.units.at(1).programs.at(1).days.at(3).points.at(0).mode, rd5::Mode::kOff);
  EXPECT_FALSE(loaded.deserialize(blob.data(), n - 1));  // truncated
  blob[0] = 7;
  EXPECT_FALSE(loaded.deserialize(blob.data(), n));  // unknown format
  EXPECT_EQ(c.serialize(blob.data(), 10), 0U);
  // A full configuration fits the stated maximum.
  ScheduleConfig full;
  for (auto& u : full.units) {
    for (auto& prog : u.programs) {
      for (auto& day : prog.days) {
        for (uint16_t i = 0; i < kMaxPointsPerDay; ++i) {
          add(day, i, 0, 50);
        }
      }
    }
  }
  EXPECT_GT(full.serialize(blob.data(), blob.size()), 0U);
}

}  // namespace
}  // namespace atrea::schedule
