// SPDX-License-Identifier: Apache-2.0
#include "atrea/schedule/program.hpp"

#include <algorithm>

#include "atrea/model/clock_drift.hpp"

namespace atrea::schedule {
namespace {

constexpr uint8_t kFormat = 1;
constexpr int64_t kMinutesPerDay = 1440;

std::optional<int64_t> civilMinutes(const model::Clock& c) {
  const auto s = model::civilSeconds(c);
  return s ? std::optional<int64_t>(*s / 60) : std::nullopt;
}

bool inRange(uint16_t mmdd, uint16_t from, uint16_t to) {
  return from <= to ? (mmdd >= from && mmdd <= to) : (mmdd >= from || mmdd <= to);
}

class Writer {
 public:
  Writer(uint8_t* out, std::size_t capacity) : out_(out), capacity_(capacity) {}
  void u8(uint8_t v) {
    if (pos_ < capacity_) {
      out_[pos_] = v;  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    }
    ++pos_;
  }
  void u16(uint16_t v) {
    u8(static_cast<uint8_t>(v));
    u8(static_cast<uint8_t>(v >> 8U));
  }
  [[nodiscard]] std::size_t size() const { return pos_ <= capacity_ ? pos_ : 0; }

 private:
  uint8_t* out_;
  std::size_t capacity_;
  std::size_t pos_ = 0;
};

class Reader {
 public:
  Reader(const uint8_t* in, std::size_t size) : in_(in), size_(size) {}
  uint8_t u8() {
    if (pos_ >= size_) {
      ok_ = false;
      return 0;
    }
    return in_[pos_++];  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
  }
  uint16_t u16() {
    const uint8_t lo = u8();
    return static_cast<uint16_t>(lo | (u8() << 8U));
  }
  [[nodiscard]] bool done() const { return ok_ && pos_ == size_; }
  [[nodiscard]] bool ok() const { return ok_; }

 private:
  const uint8_t* in_;
  std::size_t size_;
  std::size_t pos_ = 0;
  bool ok_ = true;
};

bool readDay(Reader& r, DayProgram& d) {
  d.count = r.u8();
  if (d.count > kMaxPointsPerDay) {
    return false;
  }
  for (std::size_t i = 0; i < d.count; ++i) {
    SwitchPoint& p = d.points.at(i);
    p.minute = r.u16();
    p.power = r.u8();
    const auto mode = rd5::toMode(r.u8());
    if (!mode) {
      return false;
    }
    p.mode = *mode;
  }
  return r.ok() && validDay(d);
}

}  // namespace

bool WeekProgram::empty() const {
  return std::all_of(days.begin(), days.end(), [](const DayProgram& d) { return d.count == 0; });
}

bool validDay(const DayProgram& day) {
  if (day.count > kMaxPointsPerDay) {
    return false;
  }
  for (std::size_t i = 0; i < day.count; ++i) {
    const SwitchPoint& p = day.points.at(i);
    if (p.minute >= kMinutesPerDay || (i > 0 && p.minute <= day.points.at(i - 1).minute)) {
      return false;
    }
  }
  return true;
}

std::optional<rd5::Season> seasonFor(const ScheduleConfig& config,
                                     const std::optional<rd5::Season>& unitSeason,
                                     const model::Clock& local) {
  switch (config.seasonSource) {
    case SeasonSource::kUnit:
      return unitSeason;
    case SeasonSource::kManual:
      return config.manualSeason;
    case SeasonSource::kDates: {
      if (local.month < 1 || local.month > 12) {
        return std::nullopt;
      }
      const auto mmdd = static_cast<uint16_t>(local.month * 100 + local.day);
      return inRange(mmdd, config.heatingFrom, config.heatingTo) ? rd5::Season::kHeating
                                                                 : rd5::Season::kNonHeating;
    }
  }
  return std::nullopt;
}

std::optional<ActivePoint> activePoint(const WeekProgram& program, const LocalTime& now) {
  const auto nowMinutes = civilMinutes(now.clock);
  if (!nowMinutes || now.weekday > 6) {
    return std::nullopt;
  }
  const int64_t minuteOfDay = int64_t{now.clock.hour} * 60 + now.clock.minute;
  const int64_t todayStart = *nowMinutes - minuteOfDay;
  for (int back = 0; back <= 7; ++back) {
    const auto day = static_cast<uint8_t>((now.weekday + 7 - (back % 7)) % 7);
    const DayProgram& d = program.days.at(day);
    for (std::size_t i = d.count; i-- > 0;) {
      const SwitchPoint& p = d.points.at(i);
      if (back > 0 || p.minute <= minuteOfDay) {
        return ActivePoint{p, todayStart - back * kMinutesPerDay + p.minute, day};
      }
    }
  }
  return std::nullopt;
}

std::optional<ActivePoint> nextPoint(const WeekProgram& program, const LocalTime& now) {
  const auto nowMinutes = civilMinutes(now.clock);
  if (!nowMinutes || now.weekday > 6) {
    return std::nullopt;
  }
  const int64_t minuteOfDay = int64_t{now.clock.hour} * 60 + now.clock.minute;
  const int64_t todayStart = *nowMinutes - minuteOfDay;
  for (int ahead = 0; ahead <= 7; ++ahead) {
    const auto day = static_cast<uint8_t>((now.weekday + ahead) % 7);
    const DayProgram& d = program.days.at(day);
    for (std::size_t i = 0; i < d.count; ++i) {
      const SwitchPoint& p = d.points.at(i);
      if (ahead > 0 || p.minute > minuteOfDay) {
        return ActivePoint{p, todayStart + ahead * kMinutesPerDay + p.minute, day};
      }
    }
  }
  return std::nullopt;
}

std::size_t ScheduleConfig::serialize(uint8_t* out, std::size_t capacity) const {
  Writer w(out, capacity);
  w.u8(kFormat);
  w.u8(static_cast<uint8_t>(seasonSource));
  w.u8(static_cast<uint8_t>(manualSeason));
  w.u16(heatingFrom);
  w.u16(heatingTo);
  w.u8(static_cast<uint8_t>(units.size()));
  for (const UnitSchedule& u : units) {
    w.u8(u.enabled ? 1 : 0);
    for (const WeekProgram& prog : u.programs) {
      for (const DayProgram& d : prog.days) {
        w.u8(d.count);
        for (std::size_t i = 0; i < d.count; ++i) {
          w.u16(d.points.at(i).minute);
          w.u8(static_cast<uint8_t>(d.points.at(i).power));
          w.u8(static_cast<uint8_t>(d.points.at(i).mode));
        }
      }
    }
  }
  return w.size();
}

bool ScheduleConfig::deserialize(const uint8_t* data, std::size_t size) {
  Reader r(data, size);
  ScheduleConfig c;
  if (r.u8() != kFormat) {
    return false;
  }
  const uint8_t source = r.u8();
  const uint8_t season = r.u8();
  c.heatingFrom = r.u16();
  c.heatingTo = r.u16();
  if (source > 2 || season > 1 || r.u8() != kUnitCount) {
    return false;
  }
  c.seasonSource = static_cast<SeasonSource>(source);
  c.manualSeason = season == 0 ? rd5::Season::kHeating : rd5::Season::kNonHeating;
  for (UnitSchedule& u : c.units) {
    u.enabled = r.u8() == 1;
    for (WeekProgram& prog : u.programs) {
      for (DayProgram& d : prog.days) {
        if (!readDay(r, d)) {
          return false;
        }
      }
    }
  }
  if (!r.done()) {
    return false;
  }
  *this = c;
  return true;
}

}  // namespace atrea::schedule
