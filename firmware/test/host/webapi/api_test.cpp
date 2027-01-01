// SPDX-License-Identifier: Apache-2.0
#include "atrea/webapi/api.hpp"

#include <gtest/gtest.h>

#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "cJSON.h"

namespace atrea::webapi {
namespace {

constexpr uint32_t kIterations = 10;

class FakeData final : public DataSource {
 public:
  FakeData() {
    auto& s = units[0].state;
    units[0].id = 1;
    units[0].name = "DUPLEX 280 ECV5";
    units[0].enabled = true;
    units[0].nowMs = 50'000;
    s.link.online = true;
    s.link.lastOkMs = 48'000;
    s.updatedAtMs[poll::index(poll::BatchId::kControl)] = 48'000;
    s.control.sources.fill(rd5::ControlSource::kSchedule);
    s.control.power = 35;
    s.control.mode = rd5::Mode::kVentilation;
    s.control.temperature = rd5::DeciCelsius{240};
    s.sensors.temperatures[0] = rd5::DeciCelsius{-55};
    s.season = rd5::Season::kHeating;
    s.alarms.set(11122 - rd5::kAlarmFirst);
    units[1].id = 2;
    units[1].name = "DUPLEX 380 \"ECV5\"";  // exercises escaping
    units[1].enabled = true;
  }
  [[nodiscard]] std::size_t unitCount() const override { return 2; }
  [[nodiscard]] UnitView unit(std::size_t i) const override { return units.at(i); }
  [[nodiscard]] HealthView health() const override {
    return {"0.0.1", "v5.5.7", 123, 200000, 190000, -60, true};
  }
  std::array<UnitView, 2> units{};
};

class ApiTest : public ::testing::Test {
 protected:
  ApiTest() : api(users, sessions, throttle, data) {
    EXPECT_EQ(users.add("admin", "correct horse battery", Role::kAdmin, kIterations),
              UserStore::Result::kOk);
    EXPECT_EQ(users.add("guest", "another good phrase", Role::kViewer, kIterations),
              UserStore::Result::kOk);
  }

  struct Result {
    int status;
    std::string body;
    std::string setCookie;
    uint32_t retryAfter;
    std::string contentType;
  };

  Result call(Method m, std::string_view path, std::string_view cookie = {},
              std::string_view body = {}, bool csrf = true, uint32_t ip = 1, uint32_t now = 1000) {
    std::vector<char> buffer(8192);
    Response res(buffer.data(), buffer.size());
    Request req;
    req.method = m;
    req.path = path;
    req.cookieHeader = cookie;
    req.requestedWith = csrf ? kCsrfHeaderValue : "";
    req.body = body;
    req.clientAddress = ip;
    req.nowS = now;
    api.handle(req, res);
    // Every status the API returns must map to its own HTTP status line.
    const char* line = statusLine(res.status);
    EXPECT_NE(line, nullptr) << "no status line for " << res.status;
    if (line != nullptr) {
      EXPECT_EQ(std::string(line).substr(0, 3), std::to_string(res.status));
    }
    return {res.status, std::string(res.body, res.length), res.setCookie.data(), res.retryAfterS,
            res.contentType};
  }

  std::string loginCookie(const char* user = "admin", const char* pass = "correct horse battery") {
    const std::string body =
        std::string(R"({"username":")") + user + R"(","password":")" + pass + R"("})";
    const auto r = call(Method::kPost, "/api/auth/login", {}, body);
    EXPECT_EQ(r.status, 200) << r.body;
    // "sid=<token>; Path=/..." -> "sid=<token>"
    return r.setCookie.substr(0, r.setCookie.find(';'));
  }

  UserStore users;
  SessionManager sessions;
  LoginThrottle throttle;
  FakeData data;
  Api api;
};

TEST_F(ApiTest, LoginSetsSecureCookie) {
  const auto r = call(Method::kPost, "/api/auth/login", {},
                      R"({"username":"admin","password":"correct horse battery"})");
  ASSERT_EQ(r.status, 200);
  EXPECT_EQ(r.body, R"({"username":"admin","role":"admin"})");
  EXPECT_NE(r.setCookie.find("sid="), std::string::npos);
  for (const char* attr : {"HttpOnly", "Secure", "SameSite=Strict", "Path=/"}) {
    EXPECT_NE(r.setCookie.find(attr), std::string::npos) << attr;
  }
}

TEST_F(ApiTest, LoginFailures) {
  EXPECT_EQ(call(Method::kPost, "/api/auth/login", {}, R"({"username":"admin","password":"nope"})")
                .status,
            401);
  EXPECT_EQ(
      call(Method::kPost, "/api/auth/login", {}, R"({"username":"nobody","password":"x"})").status,
      401);
  EXPECT_EQ(call(Method::kPost, "/api/auth/login", {}, "not json").status, 400);
  EXPECT_EQ(call(Method::kPost, "/api/auth/login", {}, R"({"username":1})").status, 400);
  EXPECT_EQ(call(Method::kGet, "/api/auth/login").status, 405);
}

TEST_F(ApiTest, LockoutAfterRepeatedFailures) {
  for (uint32_t i = 0; i < LoginThrottle::kFreeFailures; ++i) {
    (void)call(Method::kPost, "/api/auth/login", {}, R"({"username":"admin","password":"bad"})");
  }
  const auto r = call(Method::kPost, "/api/auth/login", {},
                      R"({"username":"admin","password":"correct horse battery"})");
  EXPECT_EQ(r.status, 429);  // even the right password is refused while locked out
  EXPECT_GT(r.retryAfter, 0U);
  const auto other = call(Method::kPost, "/api/auth/login", {},
                          R"({"username":"admin","password":"correct horse battery"})", true, 2);
  EXPECT_EQ(other.status, 200);  // a different address isn't locked out
}

TEST_F(ApiTest, CsrfHeaderRequiredForStateChanges) {
  const auto r = call(Method::kPost, "/api/auth/login", {},
                      R"({"username":"admin","password":"correct horse battery"})", false);
  EXPECT_EQ(r.status, 403);
  const std::string cookie = loginCookie();
  EXPECT_EQ(call(Method::kPost, "/api/auth/logout", cookie, {}, false).status, 403);
}

TEST_F(ApiTest, ProtectedRoutesNeedASession) {
  for (const char* path : {"/api/me", "/api/units", "/api/units/1", "/api/health", "/api/nope"}) {
    const auto r = call(Method::kGet, path);
    EXPECT_EQ(r.status, 401) << path;
    EXPECT_EQ(r.contentType, "application/problem+json");
  }
  EXPECT_EQ(call(Method::kGet, "/api/units", "sid=0000").status, 401);
}

TEST_F(ApiTest, ViewerCanReadEverythingAvailable) {
  const std::string cookie = loginCookie("guest", "another good phrase");
  EXPECT_EQ(call(Method::kGet, "/api/me", cookie).body, R"({"username":"guest","role":"viewer"})");
  EXPECT_EQ(call(Method::kGet, "/api/units", cookie).status, 200);
  EXPECT_EQ(call(Method::kGet, "/api/units/2", cookie).status, 200);
  EXPECT_EQ(call(Method::kGet, "/api/health", cookie).status, 200);
  EXPECT_EQ(call(Method::kGet, "/api/units/3", cookie).status, 404);
  EXPECT_EQ(call(Method::kGet, "/api/units/x", cookie).status, 404);
  EXPECT_EQ(call(Method::kPut, "/api/units/1", cookie).status, 405);
  EXPECT_EQ(call(Method::kDelete, "/api/me", cookie).status, 405);
}

TEST_F(ApiTest, UnitJsonContent) {
  const std::string cookie = loginCookie();
  const auto r = call(Method::kGet, "/api/units/1?x=1", cookie);
  ASSERT_EQ(r.status, 200);
  cJSON* root = cJSON_Parse(r.body.c_str());
  ASSERT_NE(root, nullptr) << r.body;
  EXPECT_EQ(cJSON_GetObjectItem(root, "id")->valueint, 1);
  EXPECT_TRUE(cJSON_IsTrue(cJSON_GetObjectItem(root, "online")));
  EXPECT_EQ(cJSON_GetObjectItem(root, "age_s")->valueint, 2);
  EXPECT_TRUE(cJSON_IsFalse(cJSON_GetObjectItem(root, "stale")));
  const cJSON* control = cJSON_GetObjectItem(root, "control");
  EXPECT_EQ(cJSON_GetObjectItem(control, "power")->valueint, 35);
  EXPECT_STREQ(cJSON_GetObjectItem(control, "mode")->valuestring, "ventilation");
  EXPECT_DOUBLE_EQ(cJSON_GetObjectItem(control, "temperature")->valuedouble, 24.0);
  const cJSON* sensors = cJSON_GetObjectItem(root, "sensors");
  EXPECT_DOUBLE_EQ(cJSON_GetObjectItem(sensors, "outdoor")->valuedouble, -5.5);
  EXPECT_TRUE(cJSON_IsNull(cJSON_GetObjectItem(sensors, "indoor")));
  const cJSON* alarms = cJSON_GetObjectItem(root, "alarms");
  ASSERT_EQ(cJSON_GetArraySize(alarms), 1);
  EXPECT_STREQ(cJSON_GetObjectItem(cJSON_GetArrayItem(alarms, 0), "id")->valuestring, "D11122");
  EXPECT_STREQ(cJSON_GetObjectItem(cJSON_GetArrayItem(alarms, 0), "severity")->valuestring,
               "warning");
  cJSON_Delete(root);
}

TEST_F(ApiTest, UnitsListAndSnapshotAreValidJson) {
  const std::string cookie = loginCookie();
  const auto r = call(Method::kGet, "/api/units", cookie);
  cJSON* root = cJSON_Parse(r.body.c_str());
  ASSERT_NE(root, nullptr) << r.body;
  const cJSON* list = cJSON_GetObjectItem(root, "units");
  ASSERT_EQ(cJSON_GetArraySize(list), 2);
  const cJSON* second = cJSON_GetArrayItem(list, 1);
  EXPECT_STREQ(cJSON_GetObjectItem(second, "name")->valuestring, "DUPLEX 380 \"ECV5\"");
  EXPECT_TRUE(cJSON_IsNull(cJSON_GetObjectItem(second, "control")));  // never polled
  EXPECT_TRUE(cJSON_IsTrue(cJSON_GetObjectItem(second, "stale")));
  cJSON_Delete(root);

  std::vector<char> buf(8192);
  const std::size_t n = api.writeSnapshot(buf.data(), buf.size());
  ASSERT_GT(n, 0U);
  cJSON* snap = cJSON_ParseWithLength(buf.data(), n);
  ASSERT_NE(snap, nullptr);
  EXPECT_STREQ(cJSON_GetObjectItem(snap, "type")->valuestring, "snapshot");
  cJSON_Delete(snap);
  EXPECT_EQ(api.writeSnapshot(buf.data(), 100), 0U);  // too small: reported, not truncated
}

TEST_F(ApiTest, LogoutRevokesSession) {
  const std::string cookie = loginCookie();
  const auto r = call(Method::kPost, "/api/auth/logout", cookie);
  EXPECT_EQ(r.status, 204);
  EXPECT_NE(r.setCookie.find("Max-Age=0"), std::string::npos);
  EXPECT_EQ(call(Method::kGet, "/api/me", cookie).status, 401);
}

TEST_F(ApiTest, DeeplyNestedJsonRejectedBeforeParsing) {
  // ~1000 levels fit in 2 KB and would recurse deep enough to overflow the server task stack.
  const std::string deep = std::string(1000, '[') + std::string(1000, ']');
  EXPECT_EQ(call(Method::kPost, "/api/auth/login", {}, deep).status, 400);
  const std::string quoted =
      R"({"username":"admin","password":"correct horse battery","x":"[[[[[[[[[[[["})";
  EXPECT_EQ(call(Method::kPost, "/api/auth/login", {}, quoted).status, 200);  // brackets in strings
}

TEST(JsonDepth, Counting) {
  EXPECT_EQ(jsonNestingDepth(""), 0U);
  EXPECT_EQ(jsonNestingDepth(R"({"a":1})"), 1U);
  EXPECT_EQ(jsonNestingDepth(R"({"a":[{"b":[]}]})"), 4U);
  EXPECT_EQ(jsonNestingDepth(R"({"a":"[{\"[\"}"})"), 1U);  // escaped quote inside a string
  EXPECT_EQ(jsonNestingDepth("]]]"), 0U);                  // unbalanced closers don't underflow
  EXPECT_EQ(jsonNestingDepth(std::string(kMaxJsonDepth + 1, '[')), kMaxJsonDepth + 1);
}

TEST_F(ApiTest, OversizedBodyRejected) {
  const std::string big(kMaxBodySize + 1, 'x');
  EXPECT_EQ(call(Method::kPost, "/api/auth/login", {}, big).status, 413);
}

TEST_F(ApiTest, AuthenticateForWebSocket) {
  const std::string cookie = loginCookie();
  EXPECT_TRUE(api.authenticate("theme=dark; " + cookie, 1000).has_value());
  EXPECT_FALSE(api.authenticate("theme=dark", 1000).has_value());
}

class FakeSetup final : public SetupHandler {
 public:
  std::size_t scan(WifiNetwork* out, std::size_t max) override {
    const std::size_t n = max < 2 ? max : 2;
    if (n > 0) {
      std::snprintf(out[0].ssid.data(), out[0].ssid.size(), "%s", "HomeWiFi");  // NOLINT
      out[0].rssi = -40;
    }
    if (n > 1) {
      std::snprintf(out[1].ssid.data(), out[1].ssid.size(), "%s", "Guest \"open\"");  // NOLINT
      out[1].rssi = -70;
      out[1].open = true;
    }
    return n;
  }
  bool submit(const SetupConfig& c, uint32_t& remainingS) override {
    return confirmation_.submit(c, now, remainingS);
  }
  SetupConfirmation::Status confirmation() override { return confirmation_.status(now); }
  SetupSaved saved() override {
    SetupSaved s;
    std::snprintf(s.wifiSsid.data(), s.wifiSsid.size(), "%s", "HomeWiFi");              // NOLINT
    std::snprintf(s.units[0].host.data(), s.units[0].host.size(), "%s", "192.0.2.10");  // NOLINT
    s.units[1].port = 5021;
    return s;
  }
  std::optional<SetupConfig> press() { return confirmation_.confirm(now); }
  uint32_t now = 1000;

 private:
  SetupConfirmation confirmation_;
};

constexpr const char* kSetupBody =
    R"({"wifi":{"ssid":"HomeWiFi","password":"wifi-pass-123"},)"
    R"("admin":{"username":"owner","password":"correct horse battery"},)"
    R"("units":[{"host":"192.0.2.10"},{"host":"192.0.2.11","port":502}]})";

TEST_F(ApiTest, StatusReportsNormalModeAndSetupRoutesDontExist) {
  EXPECT_EQ(call(Method::kGet, "/api/setup/status").body,
            R"({"mode":"normal","accounts_exist":false})");
  EXPECT_EQ(call(Method::kGet, "/api/setup/networks").status, 404);
  EXPECT_EQ(call(Method::kPost, "/api/setup", {}, kSetupBody).status, 404);
}

TEST_F(ApiTest, SetupModeOffersOnlySetup) {
  FakeSetup setup;
  api.enableSetup(&setup);
  EXPECT_TRUE(api.inSetupMode());
  EXPECT_EQ(call(Method::kGet, "/api/setup/status").body,
            R"({"mode":"setup","accounts_exist":false})");
  EXPECT_EQ(call(Method::kPost, "/api/auth/login", {},
                 R"({"username":"admin","password":"correct horse battery"})")
                .status,
            409);
  EXPECT_EQ(call(Method::kGet, "/api/units").status, 409);

  const auto nets = call(Method::kGet, "/api/setup/networks");
  ASSERT_EQ(nets.status, 200);
  cJSON* root = cJSON_Parse(nets.body.c_str());
  ASSERT_NE(root, nullptr) << nets.body;
  const cJSON* list = cJSON_GetObjectItem(root, "networks");
  ASSERT_EQ(cJSON_GetArraySize(list), 2);
  EXPECT_STREQ(cJSON_GetObjectItem(cJSON_GetArrayItem(list, 1), "ssid")->valuestring,
               "Guest \"open\"");
  cJSON_Delete(root);

  EXPECT_EQ(call(Method::kPost, "/api/setup", {}, kSetupBody, false).status, 403);  // CSRF
  const auto bad = call(Method::kPost, "/api/setup", {}, R"({"wifi":{}})");
  EXPECT_EQ(bad.status, 400);
  EXPECT_NE(bad.body.find("Wi-Fi network name"), std::string::npos);
  EXPECT_EQ(call(Method::kGet, "/api/setup/confirmation").body,
            R"({"state":"idle","remaining_s":0,"ssid":""})");

  const auto accepted = call(Method::kPost, "/api/setup", {}, kSetupBody);
  EXPECT_EQ(accepted.status, 202) << accepted.body;
  EXPECT_EQ(accepted.body, R"({"state":"waiting","remaining_s":60,"ssid":"HomeWiFi"})");

  setup.now += 10;  // a second submission while the first waits is refused
  const auto busy = call(Method::kPost, "/api/setup", {}, kSetupBody);
  EXPECT_EQ(busy.status, 409);
  EXPECT_EQ(busy.retryAfter, 50U);
  EXPECT_EQ(call(Method::kGet, "/api/setup/confirmation").body,
            R"({"state":"waiting","remaining_s":50,"ssid":"HomeWiFi"})");

  const auto confirmed = setup.press();  // the button
  ASSERT_TRUE(confirmed.has_value());
  EXPECT_STREQ(confirmed->adminUsername.data(), "owner");
  EXPECT_STREQ(confirmed->units[1].host.data(), "192.0.2.11");
  EXPECT_EQ(call(Method::kGet, "/api/setup/confirmation").body,
            R"({"state":"confirmed","remaining_s":0,"ssid":"HomeWiFi"})");
  EXPECT_EQ(call(Method::kPost, "/api/setup", {}, kSetupBody).status, 409);  // restarting

  EXPECT_EQ(call(Method::kGet, "/api/setup").status, 405);
  EXPECT_EQ(call(Method::kPost, "/api/setup/confirmation").status, 405);
  EXPECT_EQ(call(Method::kGet, "/api/setup/other").status, 404);
  EXPECT_EQ(call(Method::kGet, "/api/setup/saved").status, 404);  // new device: nothing saved
  const std::string deep = std::string(100, '[') + std::string(100, ']');
  EXPECT_EQ(call(Method::kPost, "/api/setup", {}, deep).status, 400);
}

TEST_F(ApiTest, WifiFallbackKeepsAccountsAndCanBeLeft) {
  FakeSetup setup;
  api.enableSetup(&setup, true);  // device already set up, but can't join its Wi-Fi
  EXPECT_EQ(call(Method::kGet, "/api/setup/status").body,
            R"({"mode":"setup","accounts_exist":true})");
  EXPECT_EQ(call(Method::kGet, "/api/setup/saved").body,
            R"({"wifi":{"ssid":"HomeWiFi"},"units":[{"host":"192.0.2.10","port":502},)"
            R"({"host":"","port":5021}]})");
  EXPECT_EQ(call(Method::kPost, "/api/setup/saved").status, 405);
  constexpr const char* kWifiOnly =
      R"({"wifi":{"ssid":"NewRouter","password":"new-wifi-pass"},"admin":{"username":"","password":""},)"
      R"("units":[{"host":"192.0.2.10"},{"host":""}]})";
  EXPECT_EQ(call(Method::kPost, "/api/setup", {}, kWifiOnly).status, 202);
  const auto cfg = setup.press();
  ASSERT_TRUE(cfg.has_value());
  EXPECT_TRUE(cfg->keepAccounts);
  EXPECT_STREQ(cfg->wifiSsid.data(), "NewRouter");

  api.disableSetup();  // the home Wi-Fi connected after all
  EXPECT_FALSE(api.inSetupMode());
  EXPECT_EQ(call(Method::kGet, "/api/setup/status").body,
            R"({"mode":"normal","accounts_exist":false})");
  EXPECT_EQ(call(Method::kPost, "/api/setup", {}, kWifiOnly).status, 404);
  EXPECT_EQ(call(Method::kGet, "/api/setup/saved").status, 404);
  EXPECT_EQ(call(Method::kGet, "/api/units").status, 401);  // back to normal routing
}

TEST(StatusLines, AcceptedIsNotAnError) {
  EXPECT_STREQ(statusLine(202), "202 Accepted");
  EXPECT_STREQ(statusLine(200), "200 OK");
  EXPECT_EQ(statusLine(418), nullptr);
}

TEST(Cookies, Parsing) {
  EXPECT_EQ(Api::cookieValue("sid=abc", "sid"), "abc");
  EXPECT_EQ(Api::cookieValue("a=1; sid=abc; b=2", "sid"), "abc");
  EXPECT_EQ(Api::cookieValue("xsid=abc; sid=def", "sid"), "def");
  EXPECT_EQ(Api::cookieValue("a=1", "sid"), "");
  EXPECT_EQ(Api::cookieValue("", "sid"), "");
}

}  // namespace
}  // namespace atrea::webapi
