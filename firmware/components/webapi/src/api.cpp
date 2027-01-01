// SPDX-License-Identifier: Apache-2.0
#include "atrea/webapi/api.hpp"

#include <algorithm>
#include <charconv>
#include <cstring>

#include "atrea/rd5/alarms.hpp"
#include "cJSON.h"

namespace atrea::webapi {
namespace {

using model::Sensor;

constexpr uint32_t kStaleAfterMs = 60'000;  // 3 x the 20 s poll interval of control/temperatures

// Appends text to a fixed char array, always NUL-terminated; silently stops when full.
template <std::size_t N>
class Text {
 public:
  explicit Text(std::array<char, N>& out) : out_(&out) { out_->fill('\0'); }
  Text& operator<<(std::string_view s) {
    for (const char c : s) {
      if (size_ + 1 < N) {
        out_->at(size_++) = c;
      }
    }
    return *this;
  }
  Text& operator<<(uint32_t v) { return digits(v, 1); }
  Text& digits(uint32_t v, int width) {
    std::array<char, 12> d{};
    const auto r = std::to_chars(d.data(), d.data() + d.size(), v);
    for (auto n = static_cast<int>(r.ptr - d.data()); n < width; ++n) {
      *this << "0";
    }
    return *this << std::string_view(d.data(), static_cast<std::size_t>(r.ptr - d.data()));
  }

 private:
  std::array<char, N>* out_;
  std::size_t size_ = 0;
};

void finish(Response& res, const JsonWriter& json) {
  if (!json.ok()) {
    res.status = 500;
    res.contentType = "application/problem+json";
    static constexpr std::string_view kOverflow =
        R"({"type":"about:blank","title":"Response too large","status":500})";
    const std::size_t n = kOverflow.size() < res.capacity ? kOverflow.size() : 0;
    std::memcpy(res.body, kOverflow.data(), n);
    res.length = n;
    return;
  }
  res.length = json.size();
}

void problem(Response& res, int status, std::string_view title, std::string_view detail = {}) {
  res.status = status;
  res.contentType = "application/problem+json";
  JsonWriter json(res.body, res.capacity);
  json.beginObject().key("type").string("about:blank").key("title").string(title);
  json.key("status").number(status);
  if (!detail.empty()) {
    json.key("detail").string(detail);
  }
  json.endObject();
  finish(res, json);
}

void optionalTemp(JsonWriter& json, std::string_view name,
                  const std::optional<rd5::DeciCelsius>& t) {
  json.key(name);
  if (t) {
    json.tenths(t->tenths);
  } else {
    json.null();
  }
}

bool isStateChanging(Method m) {
  return m == Method::kPost || m == Method::kPut || m == Method::kDelete;
}

// "/api/units/2" -> 2; nullopt for anything else.
std::optional<std::size_t> unitIndexFromPath(std::string_view path) {
  constexpr std::string_view kPrefix = "/api/units/";
  if (path.substr(0, kPrefix.size()) != kPrefix || path.size() != kPrefix.size() + 1) {
    return std::nullopt;
  }
  const char c = path.back();
  if (c < '1' || c > '9') {
    return std::nullopt;
  }
  return static_cast<std::size_t>(c - '1');
}

void setSessionCookie(Response& res, std::string_view token, uint32_t maxAgeS) {
  Text(res.setCookie) << kSessionCookie << "=" << token << "; Path=/; Max-Age=" << maxAgeS
                      << "; HttpOnly; Secure; SameSite=Strict";
}

}  // namespace

std::size_t jsonNestingDepth(std::string_view json) {
  std::size_t depth = 0;
  std::size_t deepest = 0;
  bool inString = false;
  bool escaped = false;
  for (const char c : json) {
    if (inString) {
      if (escaped) {
        escaped = false;
      } else if (c == '\\') {
        escaped = true;
      } else if (c == '"') {
        inString = false;
      }
      continue;
    }
    if (c == '"') {
      inString = true;
    } else if (c == '{' || c == '[') {
      deepest = std::max(deepest, ++depth);
    } else if ((c == '}' || c == ']') && depth > 0) {
      --depth;
    }
  }
  return deepest;
}

void writeUnit(JsonWriter& json, const UnitView& u) {
  const auto& s = u.state;
  json.beginObject();
  json.key("id").number(u.id).key("name").string(u.name).key("enabled").boolean(u.enabled);
  json.key("online").boolean(s.link.online);
  json.key("last_error").string(modbus::toString(s.link.lastError));
  const bool everPolled = s.link.lastOkMs != 0 || s.link.online;
  json.key("age_s");
  if (everPolled) {
    json.number((u.nowMs - s.link.lastOkMs) / 1000);
  } else {
    json.null();
  }
  const auto controlAt = s.updatedAtMs.at(poll::index(poll::BatchId::kControl));
  const bool hasControl = controlAt.has_value();
  const bool stale = !s.link.online || !controlAt || u.nowMs - *controlAt > kStaleAfterMs;
  json.key("stale").boolean(stale);

  json.key("control");
  if (hasControl) {
    json.beginObject().key("sources").beginObject();
    constexpr std::array<std::string_view, model::kParameterCount> kParams{"power", "mode",
                                                                           "temperature", "zone"};
    for (std::size_t i = 0; i < model::kParameterCount; ++i) {
      json.key(kParams.at(i)).string(rd5::toString(s.control.sources.at(i)));
    }
    json.endObject();
    json.key("power").number(s.control.power);
    json.key("mode").string(rd5::toString(s.control.mode));
    json.key("temperature").tenths(s.control.temperature.tenths);
    json.key("zone").string(rd5::toString(s.control.zone));
    json.endObject();
  } else {
    json.null();
  }

  json.key("sensors").beginObject();
  optionalTemp(json, "outdoor", s.temperature(Sensor::kOutdoor));
  optionalTemp(json, "supply", s.temperature(Sensor::kSupply));
  optionalTemp(json, "extract", s.temperature(Sensor::kExtract));
  optionalTemp(json, "exhaust", s.temperature(Sensor::kExhaust));
  optionalTemp(json, "indoor", s.temperature(Sensor::kIndoor));
  optionalTemp(json, "outdoor_average", s.sensors.outdoorAverage);
  json.endObject();

  json.key("season");
  if (s.season) {
    json.string(rd5::toString(*s.season));
  } else {
    json.null();
  }

  json.key("airflow").beginObject();
  json.key("supply_requested").number(s.airflow.supplyRequested);
  json.key("extract_requested").number(s.airflow.extractRequested);
  json.key("supply_actual").number(s.airflow.supplyActual);
  json.key("extract_actual").number(s.airflow.extractActual);
  json.endObject();

  json.key("outputs").beginObject();
  json.key("m1_mv").number(s.outputs.m1Millivolts).key("m2_mv").number(s.outputs.m2Millivolts);
  json.key("heating").boolean(s.outputs.heater > 0);
  json.endObject();

  json.key("config").beginObject();
  json.key("fan_control");
  if (s.config.fanControl) {
    json.string(rd5::toString(*s.config.fanControl));
  } else {
    json.null();
  }
  json.key("bypass_fitted").boolean(s.config.bypassFitted);
  json.key("circulation_damper").boolean(s.config.circulationDamper);
  json.key("filter_period_days").number(s.config.filterPeriodDays);
  json.endObject();

  json.key("alarms").beginArray();
  for (std::size_t i = 0; i < model::kAlarmSlots; ++i) {
    if (!s.alarms.test(i)) {
      continue;
    }
    const auto address = static_cast<uint16_t>(rd5::kAlarmFirst + i);
    const auto* info = rd5::findAlarm(address);
    std::array<char, 8> id{};
    Text(id) << "D" << static_cast<uint32_t>(address);
    json.beginObject().key("id").string(id.data());
    json.key("severity")
        .string(info != nullptr && info->severity == rd5::Severity::kAlarm ? "alarm" : "warning");
    json.key("description").string(info != nullptr ? info->description : "Undocumented alarm bit");
    json.endObject();
  }
  json.endArray();

  json.key("clock");
  if (s.hasData(poll::BatchId::kClock)) {
    std::array<char, 24> text{};
    Text t(text);
    t.digits(s.clock.year, 4) << "-";
    t.digits(s.clock.month, 2) << "-";
    t.digits(s.clock.day, 2) << "T";
    t.digits(s.clock.hour, 2) << ":";
    t.digits(s.clock.minute, 2) << ":";
    t.digits(s.clock.second, 2);
    json.string(text.data());
  } else {
    json.null();
  }
  json.endObject();
}

Api::Api(UserStore& users, SessionManager& sessions, LoginThrottle& throttle,
         const DataSource& data)
    : users_(&users), sessions_(&sessions), throttle_(&throttle), data_(&data) {}

std::string_view Api::cookieValue(std::string_view header, std::string_view name) {
  while (!header.empty()) {
    const std::size_t end = header.find(';');
    std::string_view part = header.substr(0, end);
    while (!part.empty() && part.front() == ' ') {
      part.remove_prefix(1);
    }
    if (part.size() > name.size() && part.substr(0, name.size()) == name &&
        part[name.size()] == '=') {
      return part.substr(name.size() + 1);
    }
    if (end == std::string_view::npos) {
      break;
    }
    header.remove_prefix(end + 1);
  }
  return {};
}

std::optional<SessionInfo> Api::authenticate(std::string_view cookieHeader, uint32_t nowS) {
  const std::string_view token = cookieValue(cookieHeader, kSessionCookie);
  if (token.empty()) {
    return std::nullopt;
  }
  return sessions_->validate(token, nowS);
}

void Api::handle(const Request& req, Response& res) {
  const std::string_view path = req.path.substr(0, req.path.find('?'));
  if (isStateChanging(req.method) && req.requestedWith != kCsrfHeaderValue) {
    problem(res, 403, "Missing X-Requested-With header");
    return;
  }
  if (req.body.size() > kMaxBodySize) {
    problem(res, 413, "Request body too large");
    return;
  }
  if (path == "/api/auth/login") {
    if (req.method != Method::kPost) {
      problem(res, 405, "Method not allowed");
      return;
    }
    login(req, res);
    return;
  }

  const auto session = authenticate(req.cookieHeader, req.nowS);
  if (!session) {
    problem(res, 401, "Sign-in required");
    return;
  }
  // Every route below needs at least the viewer role; admin-only routes arrive with control (M4).
  if (path == "/api/auth/logout") {
    if (req.method != Method::kPost) {
      problem(res, 405, "Method not allowed");
      return;
    }
    logout(req, res);
    return;
  }
  if (req.method != Method::kGet) {
    problem(res, 405, "Method not allowed");
    return;
  }
  if (path == "/api/me") {
    JsonWriter json(res.body, res.capacity);
    json.beginObject().key("username").string(session->user.data());
    json.key("role").string(toString(session->role)).endObject();
    finish(res, json);
  } else if (path == "/api/units") {
    units(res);
  } else if (const auto index = unitIndexFromPath(path)) {
    if (*index >= data_->unitCount()) {
      problem(res, 404, "No such unit");
      return;
    }
    unit(*index, res);
  } else if (path == "/api/health") {
    health(res);
  } else {
    problem(res, 404, "Not found");
  }
}

void Api::login(const Request& req, Response& res) {
  const uint32_t wait = throttle_->retryAfter(req.clientAddress, req.nowS);
  if (wait > 0) {
    res.retryAfterS = wait;
    problem(res, 429, "Too many failed sign-in attempts", "Try again later.");
    return;
  }
  if (jsonNestingDepth(req.body) > kMaxJsonDepth) {
    problem(res, 400, "JSON nested too deeply");
    return;
  }
  cJSON* root = cJSON_ParseWithLength(req.body.data(), req.body.size());
  const cJSON* name = cJSON_GetObjectItemCaseSensitive(root, "username");
  const cJSON* pass = cJSON_GetObjectItemCaseSensitive(root, "password");
  const bool wellFormed = cJSON_IsString(name) != 0 && cJSON_IsString(pass) != 0 &&
                          name->valuestring != nullptr && pass->valuestring != nullptr;
  const User* user = wellFormed ? users_->find(name->valuestring) : nullptr;
  // Verify even for unknown users (against a dummy hash with the same cost) so response time
  // doesn't reveal which usernames exist.
  PasswordHash dummy;
  dummy.iterations = users_->iterationsHint();
  const bool valid = wellFormed &&
                     verifyPassword(pass->valuestring, user != nullptr ? user->password : dummy) &&
                     user != nullptr;
  cJSON_Delete(root);
  if (!wellFormed) {
    problem(res, 400, "Expected JSON with username and password");
    return;
  }
  if (!valid) {
    throttle_->recordFailure(req.clientAddress, req.nowS);
    problem(res, 401, "Wrong username or password");
    return;
  }
  throttle_->recordSuccess(req.clientAddress);
  const SessionToken token = sessions_->create(user->nameView(), user->role, req.nowS);
  setSessionCookie(res, token.data(), kSessionAbsoluteS);
  JsonWriter json(res.body, res.capacity);
  json.beginObject().key("username").string(user->nameView());
  json.key("role").string(toString(user->role)).endObject();
  finish(res, json);
}

void Api::logout(const Request& req, Response& res) {
  sessions_->revoke(cookieValue(req.cookieHeader, kSessionCookie));
  setSessionCookie(res, "", 0);
  res.status = 204;
  res.length = 0;
}

void Api::units(Response& res) const {
  JsonWriter json(res.body, res.capacity);
  json.beginObject().key("units").beginArray();
  for (std::size_t i = 0; i < data_->unitCount(); ++i) {
    writeUnit(json, data_->unit(i));
  }
  json.endArray().endObject();
  finish(res, json);
}

void Api::unit(std::size_t index, Response& res) const {
  JsonWriter json(res.body, res.capacity);
  writeUnit(json, data_->unit(index));
  finish(res, json);
}

void Api::health(Response& res) const {
  const HealthView h = data_->health();
  JsonWriter json(res.body, res.capacity);
  json.beginObject();
  json.key("firmware").string(h.firmwareVersion).key("idf").string(h.idfVersion);
  json.key("uptime_s").number(h.uptimeS).key("free_heap").number(h.freeHeap);
  json.key("min_free_heap").number(h.minFreeHeap).key("rssi").number(h.rssi);
  json.key("time_synced").boolean(h.timeSynced);
  json.key("units").beginArray();
  for (std::size_t i = 0; i < data_->unitCount(); ++i) {
    const UnitView u = data_->unit(i);
    json.beginObject().key("id").number(u.id).key("enabled").boolean(u.enabled);
    json.key("online").boolean(u.state.link.online);
    json.key("last_error").string(modbus::toString(u.state.link.lastError));
    json.key("decode_errors").number(u.state.decodeErrors).endObject();
  }
  json.endArray().endObject();
  finish(res, json);
}

std::size_t Api::writeSnapshot(char* buffer, std::size_t capacity) const {
  JsonWriter json(buffer, capacity);
  json.beginObject().key("type").string("snapshot").key("units").beginArray();
  for (std::size_t i = 0; i < data_->unitCount(); ++i) {
    writeUnit(json, data_->unit(i));
  }
  json.endArray().endObject();
  return json.ok() ? json.size() : 0;
}

}  // namespace atrea::webapi
