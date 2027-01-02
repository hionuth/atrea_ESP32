// SPDX-License-Identifier: Apache-2.0
//
// Mode A programmes (M6): GET /api/schedule (any signed-in user), PUT /api/schedule (admin).
// Switch points are compact arrays ["HH:MM", power, mode number] so a full configuration
// (2 units x 2 seasons x 7 days x 8 points) fits one reply.
#include <charconv>
#include <string_view>

#include "api_internal.hpp"
#include "atrea/policy/write_policy.hpp"
#include "atrea/webapi/api.hpp"
#include "cJSON.h"

namespace atrea::webapi {
namespace {

using detail::finish;
using detail::problem;
using schedule::ScheduleConfig;

constexpr std::array<const char*, 2> kSeasonKeys{"heating", "non-heating"};

// "06:30" -> 390
std::optional<uint16_t> parseTime(std::string_view t) {
  if (t.size() != 5 || t[2] != ':') {
    return std::nullopt;
  }
  unsigned h = 0;
  unsigned m = 0;
  const auto r1 = std::from_chars(t.data(), t.data() + 2, h);
  const auto r2 = std::from_chars(t.data() + 3, t.data() + 5, m);
  if (r1.ec != std::errc{} || r1.ptr != t.data() + 2 || r2.ec != std::errc{} ||
      r2.ptr != t.data() + 5 || h > 23 || m > 59) {
    return std::nullopt;
  }
  return static_cast<uint16_t>(h * 60 + m);
}

// "10-01" -> 1001
std::optional<uint16_t> parseDate(std::string_view d) {
  if (d.size() != 5 || d[2] != '-') {
    return std::nullopt;
  }
  unsigned mo = 0;
  unsigned day = 0;
  const auto r1 = std::from_chars(d.data(), d.data() + 2, mo);
  const auto r2 = std::from_chars(d.data() + 3, d.data() + 5, day);
  if (r1.ec != std::errc{} || r1.ptr != d.data() + 2 || r2.ec != std::errc{} ||
      r2.ptr != d.data() + 5 || mo < 1 || mo > 12 || day < 1 || day > 31) {
    return std::nullopt;
  }
  return static_cast<uint16_t>(mo * 100 + day);
}

template <std::size_t N>
std::string_view twoDigits(std::array<char, N>& buf, unsigned a, char sep, unsigned b) {
  buf = {static_cast<char>('0' + a / 10), static_cast<char>('0' + a % 10), sep,
         static_cast<char>('0' + b / 10), static_cast<char>('0' + b % 10)};
  return {buf.data(), 5};
}

void writePoint(JsonWriter& json, const schedule::SwitchPoint& p) {
  std::array<char, 5> t{};
  json.beginArray().string(twoDigits(t, p.minute / 60U, ':', p.minute % 60U));
  json.number(p.power).number(static_cast<int64_t>(p.mode)).endArray();
}

void writeStatus(JsonWriter& json, const schedule::UnitScheduler::Status& st) {
  json.beginObject().key("running").boolean(st.running).key("waiting").string(st.waiting);
  json.key("season");
  if (st.season) {
    json.string(kSeasonKeys.at(static_cast<std::size_t>(*st.season)));
  } else {
    json.null();
  }
  for (const auto& [key, point] : {std::pair{"active", &st.active}, std::pair{"next", &st.next}}) {
    json.key(key);
    if (*point) {
      std::array<char, 5> t{};
      json.beginObject().key("weekday").number((*point)->weekday);
      json.key("time").string(
          twoDigits(t, (*point)->point.minute / 60U, ':', (*point)->point.minute % 60U));
      json.key("power").number((*point)->point.power);
      json.key("mode").number(static_cast<int64_t>((*point)->point.mode)).endObject();
    } else {
      json.null();
    }
  }
  json.key("override");
  switch (st.override) {
    case schedule::UnitScheduler::Override::kNone:
      json.null();
      break;
    case schedule::UnitScheduler::Override::kExternal:
      json.string("external");
      break;
    case schedule::UnitScheduler::Override::kApp:
      json.string("app");
      break;
  }
  json.key("override_s").number(st.overrideRemainingS).endObject();
}

// Parses one day: [["06:30", 50, 2], ...]. nullptr reason = ok.
const char* parseDay(const cJSON* day, schedule::DayProgram& out, const UnitView& unit) {
  if (cJSON_IsArray(day) == 0 ||
      cJSON_GetArraySize(day) > static_cast<int>(schedule::kMaxPointsPerDay)) {
    return "each day is a list of at most 8 switch points";
  }
  const policy::PowerRange range = policy::powerRange(unit.state.config.fanControl);
  const bool configKnown = unit.state.hasData(poll::BatchId::kConfig) &&
                           unit.state.hasData(poll::BatchId::kCoilConfig) &&
                           unit.state.hasData(poll::BatchId::kCirculationDamper);
  out = {};
  const cJSON* point = nullptr;
  cJSON_ArrayForEach(point, day) {
    const cJSON* t = cJSON_GetArrayItem(point, 0);
    const cJSON* p = cJSON_GetArrayItem(point, 1);
    const cJSON* m = cJSON_GetArrayItem(point, 2);
    const auto minute = cJSON_IsString(t) != 0 && t->valuestring != nullptr
                            ? parseTime(t->valuestring)
                            : std::nullopt;
    if (cJSON_GetArraySize(point) != 3 || !minute || cJSON_IsNumber(p) == 0 ||
        cJSON_IsNumber(m) == 0 || p->valueint < 0 || p->valueint > 100 ||
        p->valuedouble != static_cast<double>(p->valueint)) {
      return R"(a switch point is ["HH:MM", power 0-100, mode number])";
    }
    const auto mode = rd5::toMode(static_cast<uint16_t>(m->valueint));
    if (!mode || m->valuedouble != static_cast<double>(m->valueint) || m->valueint < 0) {
      return "unknown mode number";
    }
    const auto power = static_cast<uint16_t>(p->valueint);
    if (configKnown && !policy::powerAllowed(range, power)) {
      return "a power value isn't allowed for the unit's fan control";
    }
    if (configKnown && !policy::modeAvailable(*mode, unit.state) &&
        *mode != rd5::Mode::kNightPrecooling) {  // depends on the season, checked when applied
      return "a mode isn't available on this unit";
    }
    out.points.at(out.count++) = {*minute, power, *mode};
  }
  return schedule::validDay(out) ? nullptr : "switch points must be in time order, one per minute";
}

const char* parseUnit(const cJSON* unit, schedule::UnitSchedule& out, const UnitView& view) {
  const cJSON* enabled = cJSON_GetObjectItemCaseSensitive(unit, "enabled");
  const cJSON* programs = cJSON_GetObjectItemCaseSensitive(unit, "programs");
  if (cJSON_IsBool(enabled) == 0 || cJSON_IsObject(programs) == 0) {
    return R"(each unit has "enabled" and "programs")";
  }
  out.enabled = cJSON_IsTrue(enabled) != 0;
  for (std::size_t season = 0; season < 2; ++season) {
    const cJSON* week = cJSON_GetObjectItemCaseSensitive(programs, kSeasonKeys.at(season));
    if (cJSON_IsArray(week) == 0 || cJSON_GetArraySize(week) != 7) {
      return "each programme is a list of 7 days, Monday first";
    }
    for (int d = 0; d < 7; ++d) {
      if (const char* why =
              parseDay(cJSON_GetArrayItem(week, d),
                       out.programs.at(season).days.at(static_cast<std::size_t>(d)), view)) {
        return why;
      }
    }
  }
  return nullptr;
}

const char* parseSchedule(const cJSON* root, ScheduleConfig& c, const DataSource& data) {
  const cJSON* source = cJSON_GetObjectItemCaseSensitive(root, "season_source");
  const cJSON* manual = cJSON_GetObjectItemCaseSensitive(root, "manual_season");
  const cJSON* from = cJSON_GetObjectItemCaseSensitive(root, "heating_from");
  const cJSON* to = cJSON_GetObjectItemCaseSensitive(root, "heating_to");
  const cJSON* units = cJSON_GetObjectItemCaseSensitive(root, "units");
  if (cJSON_IsString(source) == 0 || cJSON_IsString(manual) == 0 || cJSON_IsString(from) == 0 ||
      cJSON_IsString(to) == 0 || cJSON_IsArray(units) == 0 ||
      cJSON_GetArraySize(units) != static_cast<int>(schedule::kUnitCount)) {
    return "expected season_source, manual_season, heating_from, heating_to and two units";
  }
  const std::string_view src = source->valuestring;
  if (src == "unit") {
    c.seasonSource = schedule::SeasonSource::kUnit;
  } else if (src == "manual") {
    c.seasonSource = schedule::SeasonSource::kManual;
  } else if (src == "dates") {
    c.seasonSource = schedule::SeasonSource::kDates;
  } else {
    return "season_source is unit, manual or dates";
  }
  const std::string_view season = manual->valuestring;
  if (season != "heating" && season != "non-heating") {
    return "manual_season is heating or non-heating";
  }
  c.manualSeason = season == "heating" ? rd5::Season::kHeating : rd5::Season::kNonHeating;
  const auto f = parseDate(from->valuestring);
  const auto t = parseDate(to->valuestring);
  if (!f || !t) {
    return R"(heating_from and heating_to are dates "MM-DD")";
  }
  c.heatingFrom = *f;
  c.heatingTo = *t;
  for (std::size_t u = 0; u < schedule::kUnitCount; ++u) {
    if (const char* why = parseUnit(cJSON_GetArrayItem(units, static_cast<int>(u)), c.units.at(u),
                                    data.unit(u))) {
      return why;
    }
  }
  return nullptr;
}

void writeSchedule(JsonWriter& json, const ScheduleConfig& c, ScheduleHandler& handler) {
  std::array<char, 5> buf{};
  json.beginObject().key("season_source");
  switch (c.seasonSource) {
    case schedule::SeasonSource::kUnit:
      json.string("unit");
      break;
    case schedule::SeasonSource::kManual:
      json.string("manual");
      break;
    case schedule::SeasonSource::kDates:
      json.string("dates");
      break;
  }
  json.key("manual_season").string(kSeasonKeys.at(static_cast<std::size_t>(c.manualSeason)));
  json.key("heating_from").string(twoDigits(buf, c.heatingFrom / 100U, '-', c.heatingFrom % 100U));
  json.key("heating_to").string(twoDigits(buf, c.heatingTo / 100U, '-', c.heatingTo % 100U));
  json.key("units").beginArray();
  for (std::size_t u = 0; u < c.units.size(); ++u) {
    const schedule::UnitSchedule& unit = c.units.at(u);
    json.beginObject().key("enabled").boolean(unit.enabled).key("programs").beginObject();
    for (std::size_t season = 0; season < 2; ++season) {
      json.key(kSeasonKeys.at(season)).beginArray();
      for (const schedule::DayProgram& day : unit.programs.at(season).days) {
        json.beginArray();
        for (std::size_t i = 0; i < day.count; ++i) {
          writePoint(json, day.points.at(i));
        }
        json.endArray();
      }
      json.endArray();
    }
    json.endObject().key("status");
    writeStatus(json, handler.status(u));
    json.endObject();
  }
  json.endArray().endObject();
}

}  // namespace

void Api::scheduleRoute(const Request& req, const SessionInfo& session, Response& res) {
  if (schedule_ == nullptr) {
    problem(res, 503, "Schedules unavailable");
    return;
  }
  if (req.method == Method::kGet) {
    JsonWriter json(res.body, res.capacity);
    writeSchedule(json, schedule_->config(), *schedule_);
    finish(res, json);
    return;
  }
  if (req.method != Method::kPut) {
    problem(res, 405, "Method not allowed");
    return;
  }
  if (session.role != Role::kAdmin) {
    problem(res, 403, "Admin role required");
    return;
  }
  if (jsonNestingDepth(req.body) > kMaxJsonDepth) {
    problem(res, 400, "JSON nested too deeply");
    return;
  }
  cJSON* root = cJSON_ParseWithLength(req.body.data(), req.body.size());
  ScheduleConfig next;
  const char* why = root == nullptr ? "expected a JSON object" : parseSchedule(root, next, *data_);
  cJSON_Delete(root);
  if (why != nullptr) {
    problem(res, 400, "Invalid schedule", why);
    return;
  }
  if (!schedule_->save(next)) {
    problem(res, 500, "Could not store the schedule");
    return;
  }
  JsonWriter json(res.body, res.capacity);
  writeSchedule(json, next, *schedule_);
  finish(res, json);
}

}  // namespace atrea::webapi
