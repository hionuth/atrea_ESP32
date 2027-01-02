// SPDX-License-Identifier: Apache-2.0
#include "atrea/webapi/api.hpp"

#include <algorithm>
#include <charconv>
#include <cstring>

#include "api_internal.hpp"
#include "atrea/policy/write_policy.hpp"
#include "atrea/rd5/alarms.hpp"
#include "cJSON.h"

namespace atrea::webapi {
namespace {

using detail::finish;
using detail::problem;
using detail::setSessionCookie;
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

// What an admin may ask of this unit right now (M4): the power range for its fan control and
// the modes its configuration offers. null until the configuration has been read.
void writeControls(JsonWriter& json, const UnitView& u) {
  const auto& s = u.state;
  json.key("controls");
  const bool configKnown = s.hasData(poll::BatchId::kConfig) &&
                           s.hasData(poll::BatchId::kCoilConfig) &&
                           s.hasData(poll::BatchId::kCirculationDamper);
  if (!configKnown) {
    json.null();
    return;
  }
  json.beginObject().key("enabled").boolean(u.controlEnabled).key("power");
  const policy::PowerRange range = policy::powerRange(s.config.fanControl);
  switch (range.kind) {
    case policy::PowerRange::Kind::kPercent:
      json.beginObject().key("kind").string("percent").key("min").number(range.min);
      json.key("max").number(range.max).endObject();
      break;
    case policy::PowerRange::Kind::kLevels:
      json.beginObject().key("kind").string("levels").key("max").number(range.max).endObject();
      break;
    case policy::PowerRange::Kind::kReadOnly:
      json.null();
      break;
  }
  json.key("modes").beginArray();
  for (uint16_t m = 0; m <= 7; ++m) {
    const auto mode = rd5::toMode(m);
    if (mode && policy::modeAvailable(*mode, s)) {
      json.string(rd5::toString(*mode));
    }
  }
  json.endArray().endObject();
}

// Mode B1 (M5): the unit's address (its web interface edits the programme), timed changes and
// how far its clock is off.
void writeSchedule(JsonWriter& json, const UnitView& u) {
  json.key("host").string(u.host).key("controller_schedule").boolean(u.controllerSchedule);
  json.key("overrides").beginObject();
  for (std::size_t i = 0; i < u.overrideRemainingS.size(); ++i) {
    json.key(i == 0 ? "power" : "mode");
    if (u.overrideRemainingS.at(i) > 0) {
      json.number(u.overrideRemainingS.at(i));
    } else {
      json.null();
    }
  }
  json.endObject().key("clock_drift_s");
  if (u.clockDriftS) {
    json.number(*u.clockDriftS);
  } else {
    json.null();
  }
}

}  // namespace

namespace detail {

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

void problem(Response& res, int status, std::string_view title, std::string_view detail) {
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

void setSessionCookie(Response& res, std::string_view token, uint32_t maxAgeS) {
  Text(res.setCookie) << kSessionCookie << "=" << token << "; Path=/; Max-Age=" << maxAgeS
                      << "; HttpOnly; Secure; SameSite=Strict";
}

}  // namespace detail

const char* statusLine(int status) {
  switch (status) {
    case 200:
      return "200 OK";
    case 201:
      return "201 Created";
    case 202:
      return "202 Accepted";
    case 204:
      return "204 No Content";
    case 400:
      return "400 Bad Request";
    case 401:
      return "401 Unauthorized";
    case 403:
      return "403 Forbidden";
    case 404:
      return "404 Not Found";
    case 405:
      return "405 Method Not Allowed";
    case 409:
      return "409 Conflict";
    case 413:
      return "413 Content Too Large";
    case 429:
      return "429 Too Many Requests";
    case 500:
      return "500 Internal Server Error";
    case 503:
      return "503 Service Unavailable";
    default:
      return nullptr;
  }
}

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

  writeControls(json, u);
  writeSchedule(json, u);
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

// Routes that change sessions, accounts or settings. Returns false for the read-only routes.
bool Api::authorizeAdminStream(const Request& req, Response& res) {
  if (isStateChanging(req.method) && req.requestedWith != kCsrfHeaderValue) {
    problem(res, 403, "Missing X-Requested-With header");
    return false;
  }
  if (inSetupMode()) {
    problem(res, 409, "Setup required", "Complete the setup first.");
    return false;
  }
  const auto session = authenticate(req.cookieHeader, req.nowS);
  if (!session) {
    problem(res, 401, "Sign-in required");
    return false;
  }
  if (session->role != Role::kAdmin) {
    problem(res, 403, "Admin role required");
    return false;
  }
  return true;
}

void problemResponse(Response& res, int status, std::string_view title, std::string_view detail) {
  problem(res, status, title, detail);
}

bool Api::settingsRoute(const Request& req, std::string_view path, const SessionInfo& session,
                        Response& res) {
  // Sessions (viewer or admin) reach these; user and device settings need admin.
  if (path == "/api/auth/logout") {
    if (req.method != Method::kPost) {
      problem(res, 405, "Method not allowed");
      return true;
    }
    logout(req, res);
    return true;
  }
  if (path == "/api/users/me/password") {  // any role: change one's own password
    if (req.method != Method::kPut) {
      problem(res, 405, "Method not allowed");
      return true;
    }
    changeOwnPassword(req, session, res);
    return true;
  }
  const bool usersPath = path == "/api/users" || path.substr(0, 11) == "/api/users/";
  const bool configPath = path.substr(0, 11) == "/api/config";
  const bool diagPath = path == "/api/diag" || path.substr(0, 10) == "/api/diag/";
  const bool tlsPath = path == "/api/tls" || path.substr(0, 9) == "/api/tls/";
  if (usersPath || configPath || diagPath || tlsPath) {
    if (session.role != Role::kAdmin) {
      problem(res, 403, "Admin role required");
      return true;
    }
    if (usersPath) {
      usersRoutes(req, path, session, res);
    } else if (configPath) {
      configPathRoutes(req, path, res);
    } else if (diagPath) {
      diagRoutes(req, path, res);
    } else {
      tlsRoutes(req, path, res);
    }
    return true;
  }
  return false;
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
  if (handleSetupMode(req, path, res)) {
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
  if (settingsRoute(req, path, *session, res)) {
    return;
  }
  if (controlRoute(req, path, *session, res)) {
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
  json.key("time_synced").boolean(h.timeSynced).key("schedule_mode").string(h.scheduleMode);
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

bool Api::handleSetupMode(const Request& req, std::string_view path, Response& res) {
  SetupHandler* setup = setup_.load();
  if (path == "/api/setup/status") {
    JsonWriter json(res.body, res.capacity);
    json.beginObject().key("mode").string(setup != nullptr ? "setup" : "normal");
    json.key("accounts_exist").boolean(setup != nullptr && accountsExist_.load()).endObject();
    finish(res, json);
    return true;
  }
  if (path.substr(0, 11) == "/api/setup/" || path == "/api/setup") {
    if (setup == nullptr) {
      problem(res, 404, "Not found");  // setup routes only exist in setup mode
    } else {
      setupRoutes(*setup, req, path, res);
    }
    return true;
  }
  if (setup != nullptr) {
    problem(res, 409, "Setup required", "Complete the setup first.");
    return true;
  }
  return false;
}

void Api::setupRoutes(SetupHandler& setup, const Request& req, std::string_view path,
                      Response& res) {
  if (path == "/api/setup/networks" && req.method == Method::kGet) {
    std::array<WifiNetwork, 16> networks{};
    const std::size_t n = setup.scan(networks.data(), networks.size());
    JsonWriter json(res.body, res.capacity);
    json.beginObject().key("networks").beginArray();
    for (std::size_t i = 0; i < n && i < networks.size(); ++i) {
      const WifiNetwork& w = networks.at(i);
      json.beginObject().key("ssid").string(w.ssid.data()).key("rssi").number(w.rssi);
      json.key("open").boolean(w.open).endObject();
    }
    json.endArray().endObject();
    finish(res, json);
    return;
  }
  if (path == "/api/setup" && req.method == Method::kPost) {
    if (jsonNestingDepth(req.body) > kMaxJsonDepth) {
      problem(res, 400, "JSON nested too deeply");
      return;
    }
    const SetupParse parsed = parseSetup(req.body, accountsExist_.load());
    if (!parsed.ok()) {
      problem(res, 400, "Invalid setup", parsed.detail);
      return;
    }
    uint32_t remaining = 0;
    if (!setup.submit(parsed.config, remaining)) {
      res.retryAfterS = remaining;
      problem(res, 409, "Another setup is waiting for confirmation",
              "Someone else submitted a setup that is waiting for the button. Try again when it "
              "expires.");
      return;
    }
    res.status = 202;
    JsonWriter json(res.body, res.capacity);
    json.beginObject().key("state").string("waiting").key("remaining_s").number(remaining);
    json.key("ssid").string(parsed.config.wifiSsid.data()).endObject();
    finish(res, json);
    return;
  }
  if (path == "/api/setup/confirmation" && req.method == Method::kGet) {
    const SetupConfirmation::Status st = setup.confirmation();
    JsonWriter json(res.body, res.capacity);
    json.beginObject().key("state").string(toString(st.state));
    json.key("remaining_s").number(st.remainingS).key("ssid").string(st.ssid.data()).endObject();
    finish(res, json);
    return;
  }
  if (path == "/api/setup/saved" && req.method == Method::kGet && accountsExist_.load()) {
    // Only in the Wi-Fi fallback: a new device has nothing saved. No passwords, no user names.
    const SetupSaved saved = setup.saved();
    JsonWriter json(res.body, res.capacity);
    json.beginObject().key("wifi").beginObject().key("ssid").string(saved.wifiSsid.data());
    json.endObject().key("units").beginArray();
    for (const SetupUnit& u : saved.units) {
      json.beginObject().key("host").string(u.host.data()).key("port").number(u.port).endObject();
    }
    json.endArray().endObject();
    finish(res, json);
    return;
  }
  const bool known = path == "/api/setup" || path == "/api/setup/networks" ||
                     path == "/api/setup/confirmation" ||
                     (path == "/api/setup/saved" && accountsExist_.load());
  problem(res, known ? 405 : 404, known ? "Method not allowed" : "Not found");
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
