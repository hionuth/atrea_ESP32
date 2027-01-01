// SPDX-License-Identifier: Apache-2.0
//
// Settings routes: user management, own password, unit addresses (docs/06-web-api-and-ui.md).
// Admin-only except PUT /api/users/me/password; the role check is in Api::handle.
#include <algorithm>
#include <cstring>
#include <string_view>

#include "api_internal.hpp"
#include "atrea/webapi/api.hpp"
#include "cJSON.h"

namespace atrea::webapi {
namespace {

using detail::finish;
using detail::problem;

constexpr std::string_view kUsersPrefix = "/api/users/";
constexpr std::string_view kPasswordSuffix = "/password";
// Taken by PUT /api/users/me/password, so no account may be called that.
constexpr std::string_view kReservedName = "me";

// Parsed JSON body that frees itself; strings are views into the cJSON tree.
class Body {
 public:
  explicit Body(std::string_view json)
      : root_(jsonNestingDepth(json) <= kMaxJsonDepth
                  ? cJSON_ParseWithLength(json.data(), json.size())
                  : nullptr) {}
  ~Body() { cJSON_Delete(root_); }
  Body(const Body&) = delete;
  Body& operator=(const Body&) = delete;
  Body(Body&&) = delete;
  Body& operator=(Body&&) = delete;

  [[nodiscard]] bool ok() const { return cJSON_IsObject(root_) != 0; }
  [[nodiscard]] std::optional<std::string_view> string(const char* name) const {
    const cJSON* item = cJSON_GetObjectItemCaseSensitive(root_, name);
    if (cJSON_IsString(item) == 0 || item->valuestring == nullptr) {
      return std::nullopt;
    }
    return std::string_view(item->valuestring);
  }

 private:
  cJSON* root_;
};

void userProblem(Response& res, UserStore::Result r, std::string_view name,
                 std::string_view password) {
  switch (r) {
    case UserStore::Result::kInvalidName:
      problem(res, 400, "Invalid user name",
              "Use 1-31 letters, digits, dots, dashes or underscores.");
      return;
    case UserStore::Result::kWeakPassword:
      problem(res, 400, "Password not accepted", toString(checkPasswordPolicy(name, password)));
      return;
    case UserStore::Result::kExists:
      problem(res, 409, "User already exists");
      return;
    case UserStore::Result::kFull:
      problem(res, 409, "Too many users", "The controller keeps at most 4 accounts.");
      return;
    case UserStore::Result::kNotFound:
      problem(res, 404, "No such user");
      return;
    case UserStore::Result::kHashFailed:
    case UserStore::Result::kOk:
      break;
  }
  problem(res, 500, "Could not store the accounts");
}

}  // namespace

template <typename Change>
UserStore::Result Api::commitUsers(Change change, Response& res) {
  UserStore next = *users_;
  const UserStore::Result r = change(next);
  if (r != UserStore::Result::kOk) {
    return r;
  }
  if (!settings_->saveAccounts(next)) {
    problem(res, 500, "Could not store the accounts");
    return UserStore::Result::kHashFailed;  // already answered
  }
  *users_ = next;
  return r;
}

void Api::usersRoutes(const Request& req, std::string_view path, const SessionInfo& session,
                      Response& res) {
  if (settings_ == nullptr) {
    problem(res, 503, "Settings unavailable");
    return;
  }
  if (path == "/api/users") {
    if (req.method == Method::kGet) {
      listUsers(res);
    } else if (req.method == Method::kPost) {
      addUser(req, res);
    } else {
      problem(res, 405, "Method not allowed");
    }
    return;
  }
  std::string_view rest = path.substr(kUsersPrefix.size());
  const bool passwordPath = rest.size() > kPasswordSuffix.size() &&
                            rest.substr(rest.size() - kPasswordSuffix.size()) == kPasswordSuffix;
  if (passwordPath) {
    rest.remove_suffix(kPasswordSuffix.size());
  }
  if (!validUsername(rest)) {
    problem(res, 404, "Not found");
    return;
  }
  if (passwordPath) {
    if (req.method != Method::kPut) {
      problem(res, 405, "Method not allowed");
      return;
    }
    resetPassword(req, rest, session, res);
    return;
  }
  if (req.method != Method::kDelete) {
    problem(res, 405, "Method not allowed");
    return;
  }
  deleteUser(rest, session, res);
}

void Api::listUsers(Response& res) const {
  JsonWriter json(res.body, res.capacity);
  json.beginObject().key("users").beginArray();
  for (std::size_t i = 0; i < users_->size(); ++i) {
    const User& u = users_->at(i);
    json.beginObject().key("username").string(u.nameView());
    json.key("role").string(toString(u.role)).endObject();
  }
  json.endArray().endObject();
  finish(res, json);
}

void Api::addUser(const Request& req, Response& res) {
  const Body body(req.body);
  const auto name = body.string("username");
  const auto password = body.string("password");
  const auto roleText = body.string("role");
  const auto role = roleText ? roleFromString(*roleText) : std::nullopt;
  if (!body.ok() || !name || !password || !role) {
    problem(res, 400, "Expected JSON with username, password and role (admin or viewer)");
    return;
  }
  if (*name == kReservedName) {
    problem(res, 400, "Invalid user name", "\"me\" is reserved.");
    return;
  }
  const uint32_t iterations = users_->iterationsHint();
  const UserStore::Result r = commitUsers(
      [&](UserStore& next) { return next.add(*name, *password, *role, iterations); }, res);
  if (r != UserStore::Result::kOk) {
    if (res.status < 500) {
      userProblem(res, r, *name, *password);
    }
    return;
  }
  res.status = 201;
  JsonWriter json(res.body, res.capacity);
  json.beginObject().key("username").string(*name).key("role").string(toString(*role));
  json.endObject();
  finish(res, json);
}

void Api::deleteUser(std::string_view name, const SessionInfo& session, Response& res) {
  if (name == session.user.data()) {
    // Also guarantees an admin remains: the caller is one.
    problem(res, 409, "You can't delete your own account");
    return;
  }
  const UserStore::Result r = commitUsers([&](UserStore& next) { return next.remove(name); }, res);
  if (r != UserStore::Result::kOk) {
    if (res.status < 500) {
      userProblem(res, r, name, {});
    }
    return;
  }
  sessions_->revokeUser(name);
  res.status = 204;
  res.length = 0;
}

void Api::resetPassword(const Request& req, std::string_view name, const SessionInfo& session,
                        Response& res) {
  if (name == session.user.data()) {
    problem(res, 409, "Use \"Change my password\" for your own account",
            "Changing your own password needs the current one.");
    return;
  }
  const Body body(req.body);
  const auto password = body.string("password");
  if (!body.ok() || !password) {
    problem(res, 400, "Expected JSON with password");
    return;
  }
  const uint32_t iterations = users_->iterationsHint();
  const UserStore::Result r = commitUsers(
      [&](UserStore& next) { return next.setPassword(name, *password, iterations); }, res);
  if (r != UserStore::Result::kOk) {
    if (res.status < 500) {
      userProblem(res, r, name, *password);
    }
    return;
  }
  sessions_->revokeUser(name);  // signed out everywhere: the new password applies at once
  res.status = 204;
  res.length = 0;
}

void Api::changeOwnPassword(const Request& req, const SessionInfo& session, Response& res) {
  if (settings_ == nullptr) {
    problem(res, 503, "Settings unavailable");
    return;
  }
  // Guessing the current password through a stolen session is throttled like sign-in.
  const uint32_t wait = throttle_->retryAfter(req.clientAddress, req.nowS);
  if (wait > 0) {
    res.retryAfterS = wait;
    problem(res, 429, "Too many failed attempts", "Try again later.");
    return;
  }
  const Body body(req.body);
  const auto current = body.string("current");
  const auto next = body.string("new");
  if (!body.ok() || !current || !next) {
    problem(res, 400, "Expected JSON with current and new");
    return;
  }
  const std::string_view name = session.user.data();
  const User* user = users_->find(name);
  if (user == nullptr || !verifyPassword(*current, user->password)) {
    throttle_->recordFailure(req.clientAddress, req.nowS);
    problem(res, 403, "Current password is wrong");
    return;
  }
  const uint32_t iterations = users_->iterationsHint();
  const UserStore::Result r = commitUsers(
      [&](UserStore& store) { return store.setPassword(name, *next, iterations); }, res);
  if (r != UserStore::Result::kOk) {
    if (res.status < 500) {
      userProblem(res, r, name, *next);
    }
    return;
  }
  throttle_->recordSuccess(req.clientAddress);
  // Other sessions of this user end; this one continues with a fresh token.
  sessions_->revokeUser(name);
  const SessionToken token = sessions_->create(name, session.role, req.nowS);
  detail::setSessionCookie(res, token.data(), kSessionAbsoluteS);
  res.status = 204;
  res.length = 0;
}

namespace {

constexpr std::string_view kExportFormat = "atrea-controller-config";
constexpr int kExportVersion = 1;

void writeUnits(JsonWriter& json, const std::array<SetupUnit, kSetupUnitCount>& units) {
  json.key("units").beginArray();
  for (const SetupUnit& u : units) {
    json.beginObject().key("host").string(u.host.data()).key("port").number(u.port).endObject();
  }
  json.endArray();
}

// Optional "timezone" of a settings or import body. nullopt = invalid; empty = not given.
std::optional<std::string_view> timezoneOf(const cJSON* root) {
  const cJSON* tz = cJSON_GetObjectItemCaseSensitive(root, "timezone");
  if (tz == nullptr) {
    return std::string_view{};
  }
  if (cJSON_IsString(tz) == 0 || tz->valuestring == nullptr || !validTimezone(tz->valuestring)) {
    return std::nullopt;
  }
  return std::string_view(tz->valuestring);
}

}  // namespace

void Api::configPathRoutes(const Request& req, std::string_view path, Response& res) {
  if (path == "/api/config") {
    configRoutes(req, res);
    return;
  }
  if (settings_ == nullptr) {
    problem(res, 503, "Settings unavailable");
    return;
  }
  if (path == "/api/config/export") {
    if (req.method == Method::kGet) {
      exportConfig(res);
    } else {
      problem(res, 405, "Method not allowed");
    }
    return;
  }
  if (path == "/api/config/import") {
    if (req.method == Method::kPost) {
      importConfig(req, res);
    } else {
      problem(res, 405, "Method not allowed");
    }
    return;
  }
  problem(res, 404, "Not found");
}

void Api::configRoutes(const Request& req, Response& res) {
  if (settings_ == nullptr) {
    problem(res, 503, "Settings unavailable");
    return;
  }
  if (req.method == Method::kGet) {
    const DeviceSettings current = settings_->current();
    JsonWriter json(res.body, res.capacity);
    json.beginObject().key("wifi").beginObject().key("ssid").string(current.wifiSsid.data());
    json.endObject();
    writeUnits(json, current.units);
    json.key("timezone").string(current.timezone.data()).endObject();
    finish(res, json);
    return;
  }
  if (req.method != Method::kPut) {
    problem(res, 405, "Method not allowed");
    return;
  }
  if (jsonNestingDepth(req.body) > kMaxJsonDepth) {
    problem(res, 400, "JSON nested too deeply");
    return;
  }
  const SetupParse parsed = parseUnitSettings(req.body);
  if (!parsed.ok()) {
    problem(res, 400, "Invalid settings", parsed.detail);
    return;
  }
  cJSON* root = cJSON_ParseWithLength(req.body.data(), req.body.size());
  const auto timezone = timezoneOf(root);
  std::array<char, 48> tz{};
  if (timezone && !timezone->empty()) {
    std::memcpy(tz.data(), timezone->data(), std::min(timezone->size(), tz.size() - 1));
  }
  cJSON_Delete(root);
  if (!timezone) {
    problem(res, 400, "Invalid settings",
            "time zone must be a POSIX TZ string such as "
            "EET-2EEST,M3.5.0/3,M10.5.0/4");
    return;
  }
  applySettings(parsed.config.units, tz.data(), res);
}

void Api::applySettings(const std::array<SetupUnit, kSetupUnitCount>& units,
                        std::string_view timezone, Response& res) {
  DeviceSettings next = settings_->current();
  next.units = units;
  if (!timezone.empty()) {  // not given: keep the current one
    next.timezone.fill('\0');
    std::memcpy(next.timezone.data(), timezone.data(),
                std::min(timezone.size(), next.timezone.size() - 1));
  }
  if (!settings_->saveSettings(next)) {
    problem(res, 500, "Could not store the settings");
    return;
  }
  res.status = 202;  // stored; the controller restarts to apply them
  JsonWriter json(res.body, res.capacity);
  json.beginObject().key("restart_in_s").number(3).endObject();
  finish(res, json);
}

void Api::exportConfig(Response& res) {
  // Settings worth keeping across a factory reset or a replacement board. No secrets: no Wi-Fi
  // password, no accounts (those are set up again on the device).
  const DeviceSettings current = settings_->current();
  JsonWriter json(res.body, res.capacity);
  json.beginObject().key("format").string(kExportFormat).key("version").number(kExportVersion);
  json.key("firmware").string(data_->health().firmwareVersion);
  writeUnits(json, current.units);
  json.key("timezone").string(current.timezone.data()).endObject();
  finish(res, json);
}

void Api::importConfig(const Request& req, Response& res) {
  if (jsonNestingDepth(req.body) > kMaxJsonDepth) {
    problem(res, 400, "JSON nested too deeply");
    return;
  }
  cJSON* root = cJSON_ParseWithLength(req.body.data(), req.body.size());
  const cJSON* format = cJSON_GetObjectItemCaseSensitive(root, "format");
  const cJSON* version = cJSON_GetObjectItemCaseSensitive(root, "version");
  const bool ours = cJSON_IsString(format) != 0 && format->valuestring != nullptr &&
                    kExportFormat == format->valuestring;
  const bool known = cJSON_IsNumber(version) != 0 && version->valueint == kExportVersion &&
                     version->valuedouble == static_cast<double>(kExportVersion);
  const auto timezone = timezoneOf(root);
  std::array<char, 48> tz{};
  if (timezone && !timezone->empty()) {
    std::memcpy(tz.data(), timezone->data(), std::min(timezone->size(), tz.size() - 1));
  }
  cJSON_Delete(root);
  if (!ours) {
    problem(res, 400, "Not a controller configuration file",
            "Choose a file exported from Settings → Backup.");
    return;
  }
  if (!known) {
    problem(res, 400, "Unsupported configuration version",
            "The file comes from a newer firmware; update this controller first.");
    return;
  }
  const SetupParse parsed = parseUnitSettings(req.body);
  if (!parsed.ok()) {
    problem(res, 400, "Invalid configuration file", parsed.detail);
    return;
  }
  if (!timezone) {
    problem(res, 400, "Invalid configuration file", "the time zone is not a POSIX TZ string");
    return;
  }
  applySettings(parsed.config.units, tz.data(), res);
}

void Api::diagRoutes(const Request& req, std::string_view path, Response& res) {
  if (diagnostics_ == nullptr) {
    problem(res, 503, "Diagnostics unavailable");
    return;
  }
  if (path == "/api/diag" && req.method == Method::kGet) {
    const DiagInfo info = diagnostics_->info();
    const HealthView now = data_->health();
    JsonWriter json(res.body, res.capacity);
    json.beginObject().key("firmware").string(now.firmwareVersion);
    json.key("build").string(info.build.data()).key("partition").string(info.partition);
    json.key("reset_reason").string(info.resetReason).key("uptime_s").number(now.uptimeS);
    json.key("free_heap").number(now.freeHeap).key("min_free_heap").number(now.minFreeHeap);
    json.key("largest_free_block").number(info.largestFreeBlock);
    json.key("tasks").number(info.taskCount).key("rssi").number(now.rssi);
    json.key("time_synced").boolean(now.timeSynced).key("crash");
    if (const auto crash = diagnostics_->crash()) {
      json.beginObject().key("task").string(crash->task.data());
      std::array<char, 11> hex{};
      auto hexOf = [&hex](uint32_t v) {
        static constexpr std::string_view kDigits = "0123456789abcdef";
        hex = {'0', 'x'};
        for (std::size_t i = 0; i < 8; ++i) {
          hex.at(2 + i) = kDigits[(v >> (28U - 4U * i)) & 0xFU];
        }
        return std::string_view(hex.data(), 10);
      };
      json.key("pc").string(hexOf(crash->pc)).key("backtrace").beginArray();
      for (std::size_t i = 0; i < crash->depth && i < crash->backtrace.size(); ++i) {
        json.string(hexOf(crash->backtrace.at(i)));
      }
      json.endArray().key("backtrace_complete").boolean(!crash->corrupted);
      json.key("size").number(crash->sizeBytes).endObject();
    } else {
      json.null();
    }
    json.endObject();
    finish(res, json);
    return;
  }
  if (path == "/api/diag/logs" && req.method == Method::kGet) {
    res.contentType = "text/plain; charset=utf-8";
    res.length = diagnostics_->copyLogs(res.body, res.capacity);
    return;
  }
  if (path == "/api/diag/coredump" && req.method == Method::kDelete) {
    if (!diagnostics_->eraseCrash()) {
      problem(res, 404, "No crash report stored");
      return;
    }
    res.status = 204;
    res.length = 0;
    return;
  }
  const bool known =
      path == "/api/diag" || path == "/api/diag/logs" || path == "/api/diag/coredump";
  problem(res, known ? 405 : 404, known ? "Method not allowed" : "Not found");
}

}  // namespace atrea::webapi
