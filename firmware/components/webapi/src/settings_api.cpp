// SPDX-License-Identifier: Apache-2.0
//
// Settings routes: user management, own password, unit addresses (docs/06-web-api-and-ui.md).
// Admin-only except PUT /api/users/me/password; the role check is in Api::handle.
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

void Api::configRoutes(const Request& req, Response& res) {
  if (settings_ == nullptr) {
    problem(res, 503, "Settings unavailable");
    return;
  }
  if (req.method == Method::kGet) {
    const SetupSaved saved = settings_->current();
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
  if (!settings_->saveUnits(parsed.config.units)) {
    problem(res, 500, "Could not store the settings");
    return;
  }
  res.status = 202;  // stored; the controller restarts to apply them
  JsonWriter json(res.body, res.capacity);
  json.beginObject().key("restart_in_s").number(3).endObject();
  finish(res, json);
}

}  // namespace atrea::webapi
