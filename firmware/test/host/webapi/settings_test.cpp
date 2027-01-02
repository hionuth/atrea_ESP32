// SPDX-License-Identifier: Apache-2.0
//
// Settings routes (users, own password, unit addresses) and the role matrix of the whole API.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

#include "api_fixture.hpp"
#include "cJSON.h"

namespace atrea::webapi {
namespace {

class FakeSettings final : public SettingsHandler {
 public:
  bool saveAccounts(const UserStore& u) override {
    ++accountSaves;
    if (failSaves) {
      return false;
    }
    stored = u;
    return true;
  }
  DeviceSettings current() override {
    DeviceSettings s;
    std::snprintf(s.wifiSsid.data(), s.wifiSsid.size(), "%s", "HomeWiFi");  // NOLINT
    s.units = units;
    s.timezone = timezone;
    s.controlEnabled = controlEnabled;
    s.scheduleMode = scheduleMode;
    return s;
  }
  bool saveSettings(const DeviceSettings& d) override {
    units = d.units;
    timezone = d.timezone;
    controlEnabled = d.controlEnabled;
    scheduleMode = d.scheduleMode;
    ++unitSaves;
    return !failSaves;
  }
  UserStore stored;
  std::array<SetupUnit, kSetupUnitCount> units{};
  std::array<char, 48> timezone{'E', 'E', 'T', '-', '2'};
  bool controlEnabled = false;
  DeviceSettings::ScheduleMode scheduleMode = DeviceSettings::ScheduleMode::kUnit;
  int accountSaves = 0;
  int unitSaves = 0;
  bool failSaves = false;
};

class SettingsTest : public ApiTest {
 protected:
  SettingsTest() { api.setSettings(&settings); }
  FakeSettings settings;
};

constexpr const char* kViewerPass = "another good phrase";
constexpr const char* kAdminPass = "correct horse battery";

TEST_F(SettingsTest, AdminListsAddsAndDeletesUsers) {
  const std::string admin = loginCookie();
  EXPECT_EQ(
      call(Method::kGet, "/api/users", admin).body,
      R"({"users":[{"username":"admin","role":"admin"},{"username":"guest","role":"viewer"}]})");

  const auto added = call(Method::kPost, "/api/users", admin,
                          R"({"username":"kid","password":"long enough phrase","role":"viewer"})");
  EXPECT_EQ(added.status, 201) << added.body;
  EXPECT_EQ(added.body, R"({"username":"kid","role":"viewer"})");
  ASSERT_NE(settings.stored.find("kid"), nullptr);  // stored before it counts
  EXPECT_NE(users.find("kid"), nullptr);
  EXPECT_EQ(loginCookie("kid", "long enough phrase").substr(0, 4), "sid=");

  EXPECT_EQ(call(Method::kPost, "/api/users", admin,
                 R"({"username":"kid","password":"long enough phrase","role":"viewer"})")
                .status,
            409);
  const auto weak = call(Method::kPost, "/api/users", admin,
                         R"({"username":"x","password":"short","role":"admin"})");
  EXPECT_EQ(weak.status, 400);
  EXPECT_NE(weak.body.find("at least 12"), std::string::npos);
  EXPECT_EQ(call(Method::kPost, "/api/users", admin,
                 R"({"username":"bad name","password":"long enough phrase","role":"admin"})")
                .status,
            400);
  EXPECT_EQ(call(Method::kPost, "/api/users", admin,
                 R"({"username":"me","password":"long enough phrase","role":"admin"})")
                .status,
            400);
  EXPECT_EQ(call(Method::kPost, "/api/users", admin,
                 R"({"username":"y","password":"long enough phrase","role":"owner"})")
                .status,
            400);

  // Deleting a user ends their sessions.
  const std::string kid = loginCookie("kid", "long enough phrase");
  EXPECT_EQ(call(Method::kDelete, "/api/users/kid", admin).status, 204);
  EXPECT_EQ(users.find("kid"), nullptr);
  EXPECT_EQ(call(Method::kGet, "/api/me", kid).status, 401);
  EXPECT_EQ(call(Method::kDelete, "/api/users/kid", admin).status, 404);
  EXPECT_EQ(call(Method::kDelete, "/api/users/admin", admin).status, 409);  // not yourself
  EXPECT_EQ(call(Method::kGet, "/api/users/guest", admin).status, 405);
  EXPECT_EQ(call(Method::kDelete, "/api/users/a%20b", admin).status, 404);
}

TEST_F(SettingsTest, AtMostFourUsers) {
  const std::string admin = loginCookie();
  for (const char* name : {"u3", "u4"}) {
    const std::string body = std::string(R"({"username":")") + name +
                             R"(","password":"long enough phrase","role":"viewer"})";
    EXPECT_EQ(call(Method::kPost, "/api/users", admin, body).status, 201);
  }
  const auto full = call(Method::kPost, "/api/users", admin,
                         R"({"username":"u5","password":"long enough phrase","role":"viewer"})");
  EXPECT_EQ(full.status, 409);
  EXPECT_NE(full.body.find("at most 4"), std::string::npos);
}

TEST_F(SettingsTest, NothingChangesIfTheAccountsCantBeStored) {
  const std::string admin = loginCookie();
  settings.failSaves = true;
  EXPECT_EQ(call(Method::kPost, "/api/users", admin,
                 R"({"username":"kid","password":"long enough phrase","role":"viewer"})")
                .status,
            500);
  EXPECT_EQ(users.find("kid"), nullptr);
  EXPECT_EQ(call(Method::kDelete, "/api/users/guest", admin).status, 500);
  EXPECT_NE(users.find("guest"), nullptr);
}

TEST_F(SettingsTest, AdminResetsAnotherUsersPassword) {
  const std::string admin = loginCookie();
  const std::string guest = loginCookie("guest", kViewerPass);
  EXPECT_EQ(
      call(Method::kPut, "/api/users/guest/password", admin, R"({"password":"a brand new phrase"})")
          .status,
      204);
  EXPECT_EQ(call(Method::kGet, "/api/me", guest).status, 401);  // signed out everywhere
  EXPECT_EQ(loginCookie("guest", "a brand new phrase").substr(0, 4), "sid=");
  EXPECT_EQ(
      call(Method::kPut, "/api/users/guest/password", admin, R"({"password":"short"})").status,
      400);
  EXPECT_EQ(call(Method::kPut, "/api/users/nobody/password", admin,
                 R"({"password":"a brand new phrase"})")
                .status,
            404);
  // Your own password needs the current one.
  EXPECT_EQ(
      call(Method::kPut, "/api/users/admin/password", admin, R"({"password":"a brand new phrase"})")
          .status,
      409);
}

TEST_F(SettingsTest, AnyoneChangesTheirOwnPasswordWithTheCurrentOne) {
  const std::string guest = loginCookie("guest", kViewerPass);
  const std::string otherDevice = loginCookie("guest", kViewerPass);
  EXPECT_EQ(call(Method::kPut, "/api/users/me/password", guest,
                 R"({"current":"wrong phrase here","new":"a brand new phrase"})")
                .status,
            403);
  const auto changed =
      call(Method::kPut, "/api/users/me/password", guest,
           std::string(R"({"current":")") + kViewerPass + R"(","new":"a brand new phrase"})");
  ASSERT_EQ(changed.status, 204) << changed.body;
  // This browser gets a fresh session; the other one is signed out.
  const std::string fresh = changed.setCookie.substr(0, changed.setCookie.find(';'));
  EXPECT_EQ(call(Method::kGet, "/api/me", fresh).status, 200);
  EXPECT_EQ(call(Method::kGet, "/api/me", otherDevice).status, 401);
  EXPECT_EQ(call(Method::kGet, "/api/me", guest).status, 401);
  EXPECT_EQ(loginCookie("guest", "a brand new phrase").substr(0, 4), "sid=");

  const auto weak = call(Method::kPut, "/api/users/me/password", fresh,
                         R"({"current":"a brand new phrase","new":"guest"})");
  EXPECT_EQ(weak.status, 400);
  EXPECT_EQ(call(Method::kPost, "/api/users/me/password", fresh, "{}").status, 405);
}

TEST_F(SettingsTest, GuessingTheCurrentPasswordIsThrottled) {
  const std::string guest = loginCookie("guest", kViewerPass);
  int status = 0;
  for (int i = 0; i < 10 && status != 429; ++i) {
    status = call(Method::kPut, "/api/users/me/password", guest,
                  R"({"current":"wrong phrase here","new":"a brand new phrase"})")
                 .status;
  }
  EXPECT_EQ(status, 429);
}

TEST_F(SettingsTest, AdminReadsAndChangesUnitAddresses) {
  const std::string admin = loginCookie();
  std::snprintf(settings.units[0].host.data(), settings.units[0].host.size(), "%s",  // NOLINT
                "192.0.2.10");
  EXPECT_EQ(
      call(Method::kGet, "/api/config", admin).body,
      R"({"wifi":{"ssid":"HomeWiFi"},"units":[{"host":"192.0.2.10","port":502},)"
      R"({"host":"","port":502}],"timezone":"EET-2","control_enabled":false,"schedule_mode":"unit"})");

  const auto saved = call(Method::kPut, "/api/config", admin,
                          R"({"units":[{"host":"192.0.2.20","port":5020},{"host":"unit2.lan"}]})");
  EXPECT_EQ(saved.status, 202) << saved.body;
  EXPECT_EQ(saved.body, R"({"restart_in_s":3})");
  EXPECT_STREQ(settings.units[0].host.data(), "192.0.2.20");
  EXPECT_EQ(settings.units[0].port, 5020);
  EXPECT_STREQ(settings.units[1].host.data(), "unit2.lan");
  EXPECT_EQ(settings.units[1].port, 502);

  const auto none =
      call(Method::kPut, "/api/config", admin, R"({"units":[{"host":""},{"host":""}]})");
  EXPECT_EQ(none.status, 400);
  EXPECT_NE(none.body.find("at least one unit"), std::string::npos);
  EXPECT_EQ(call(Method::kPut, "/api/config", admin,
                 R"({"units":[{"host":"192.0.2.20","port":70000},{"host":""}]})")
                .status,
            400);
  EXPECT_EQ(call(Method::kPut, "/api/config", admin, "not json").status, 400);
  EXPECT_EQ(settings.unitSaves, 1);
  EXPECT_EQ(call(Method::kDelete, "/api/config", admin).status, 405);
  EXPECT_STREQ(settings.timezone.data(), "EET-2");  // not given: kept

  const auto tz = call(Method::kPut, "/api/config", admin,
                       R"({"units":[{"host":"192.0.2.20"},{"host":""}],)"
                       R"("timezone":"EET-2EEST,M3.5.0/3,M10.5.0/4"})");
  EXPECT_EQ(tz.status, 202) << tz.body;
  EXPECT_STREQ(settings.timezone.data(), "EET-2EEST,M3.5.0/3,M10.5.0/4");
  const auto badTz =
      call(Method::kPut, "/api/config", admin,
           R"({"units":[{"host":"192.0.2.20"},{"host":""}],"timezone":"Europe/Bucharest; rm"})");
  EXPECT_EQ(badTz.status, 400);
  EXPECT_NE(badTz.body.find("POSIX TZ"), std::string::npos);
}

TEST_F(SettingsTest, ControlIsSwitchedOnExplicitlyAndNeverByAnImport) {
  const std::string admin = loginCookie();
  constexpr const char* kUnits = R"("units":[{"host":"192.0.2.10"},{"host":""}])";
  EXPECT_EQ(call(Method::kPut, "/api/config", admin,
                 std::string("{") + kUnits + R"(,"control_enabled":"yes"})")
                .status,
            400);
  EXPECT_FALSE(settings.controlEnabled);
  EXPECT_EQ(call(Method::kPut, "/api/config", admin,
                 std::string("{") + kUnits + R"(,"control_enabled":true})")
                .status,
            202);
  EXPECT_TRUE(settings.controlEnabled);
  EXPECT_EQ(call(Method::kPut, "/api/config", admin, std::string("{") + kUnits + "}").status, 202);
  EXPECT_TRUE(settings.controlEnabled);  // not given: kept
  const std::string exported = call(Method::kGet, "/api/config/export", admin).body;
  EXPECT_EQ(exported.find("control_enabled"), std::string::npos);  // not part of a backup
  settings.controlEnabled = false;
  EXPECT_EQ(call(Method::kPost, "/api/config/import", admin,
                 R"({"format":"atrea-controller-config","version":1,)"
                 R"("units":[{"host":"192.0.2.10"},{"host":""}],"control_enabled":true})")
                .status,
            202);
  EXPECT_FALSE(settings.controlEnabled);  // an import never switches control on
}

TEST_F(SettingsTest, TheControllerRunsTheScheduleOnlyWithControl) {
  const std::string admin = loginCookie();
  constexpr const char* kUnits = R"("units":[{"host":"192.0.2.10"},{"host":""}])";
  const auto refused = call(Method::kPut, "/api/config", admin,
                            std::string("{") + kUnits + R"(,"schedule_mode":"controller"})");
  EXPECT_EQ(refused.status, 400);  // control is off
  EXPECT_NE(refused.body.find("allow control first"), std::string::npos);
  EXPECT_EQ(
      call(Method::kPut, "/api/config", admin,
           std::string("{") + kUnits + R"(,"control_enabled":true,"schedule_mode":"controller"})")
          .status,
      202);
  EXPECT_EQ(settings.scheduleMode, DeviceSettings::ScheduleMode::kController);
  EXPECT_EQ(call(Method::kPut, "/api/config", admin,
                 std::string("{") + kUnits + R"(,"schedule_mode":"sometimes"})")
                .status,
            400);
  // Switching control off also ends Mode A.
  EXPECT_EQ(call(Method::kPut, "/api/config", admin,
                 std::string("{") + kUnits + R"(,"control_enabled":false})")
                .status,
            202);
  EXPECT_EQ(settings.scheduleMode, DeviceSettings::ScheduleMode::kUnit);
}

TEST_F(SettingsTest, ExportsAndImportsTheConfiguration) {
  const std::string admin = loginCookie();
  std::snprintf(settings.units[1].host.data(), settings.units[1].host.size(), "%s",  // NOLINT
                "192.0.2.11");
  settings.units[1].port = 5021;
  const auto exported = call(Method::kGet, "/api/config/export", admin);
  ASSERT_EQ(exported.status, 200);
  EXPECT_EQ(exported.body, R"({"format":"atrea-controller-config","version":1,"firmware":"0.0.1",)"
                           R"("units":[{"host":"","port":502},{"host":"192.0.2.11","port":5021}],)"
                           R"("timezone":"EET-2"})");
  EXPECT_EQ(exported.body.find("ssid"), std::string::npos);  // no Wi-Fi, no accounts
  EXPECT_EQ(exported.body.find("admin"), std::string::npos);

  // Round trip into a "new" controller.
  settings.units = {};
  settings.timezone = {'U', 'T', 'C', '0'};
  const auto imported = call(Method::kPost, "/api/config/import", admin, exported.body);
  EXPECT_EQ(imported.status, 202) << imported.body;
  EXPECT_STREQ(settings.units[1].host.data(), "192.0.2.11");
  EXPECT_EQ(settings.units[1].port, 5021);
  EXPECT_STREQ(settings.timezone.data(), "EET-2");

  EXPECT_EQ(call(Method::kPost, "/api/config/import", admin,
                 R"({"units":[{"host":"192.0.2.10"},{"host":""}]})")
                .status,
            400);  // no format marker
  const auto newer = call(Method::kPost, "/api/config/import", admin,
                          R"({"format":"atrea-controller-config","version":2,"units":[]})");
  EXPECT_EQ(newer.status, 400);
  EXPECT_NE(newer.body.find("newer firmware"), std::string::npos);
  EXPECT_EQ(call(Method::kPost, "/api/config/import", admin,
                 R"({"format":"atrea-controller-config","version":1,)"
                 R"("units":[{"host":"bad host!"},{"host":""}]})")
                .status,
            400);
  EXPECT_EQ(call(Method::kGet, "/api/config/import", admin).status, 405);
  EXPECT_EQ(call(Method::kPost, "/api/config/export", admin).status, 405);
  EXPECT_EQ(call(Method::kGet, "/api/config/other", admin).status, 404);
}

class FakeDiagnostics final : public DiagnosticsHandler {
 public:
  DiagInfo info() override {
    DiagInfo d;
    d.resetReason = "software restart";
    d.partition = "ota_1";
    std::snprintf(d.build.data(), d.build.size(), "%s", "0123456789abcdef");  // NOLINT
    d.largestFreeBlock = 65536;
    d.taskCount = 17;
    d.ipv4 = 0xC0000214U;  // 192.0.2.20
    return d;
  }
  std::optional<CrashSummary> crash() override {
    if (!hasCrash) {
      return std::nullopt;
    }
    CrashSummary c;
    std::snprintf(c.task.data(), c.task.size(), "%s", "unit1");  // NOLINT
    c.pc = 0x400d1234;
    c.backtrace[0] = 0x400d1234;
    c.backtrace[1] = 0x40081f00;
    c.depth = 2;
    c.sizeBytes = 12345;
    return c;
  }
  bool eraseCrash() override {
    const bool had = hasCrash;
    hasCrash = false;
    return had;
  }
  std::size_t copyLogs(char* out, std::size_t capacity) override {
    constexpr std::string_view kLog = "I (10) atrea: hello\n";
    const std::size_t n = kLog.size() < capacity ? kLog.size() : capacity;
    std::memcpy(out, kLog.data(), n);
    return n;
  }
  bool hasCrash = true;
};

TEST_F(SettingsTest, DiagnosticsShowTheDeviceStateLogsAndTheLastCrash) {
  const std::string admin = loginCookie();
  EXPECT_EQ(call(Method::kGet, "/api/diag", admin).status, 503);  // no handler yet
  FakeDiagnostics diag;
  api.setDiagnostics(&diag);

  const auto info = call(Method::kGet, "/api/diag", admin);
  ASSERT_EQ(info.status, 200) << info.body;
  EXPECT_EQ(
      info.body,
      R"({"firmware":"0.0.1","build":"0123456789abcdef","partition":"ota_1",)"
      R"("reset_reason":"software restart","uptime_s":123,"free_heap":200000,)"
      R"("min_free_heap":190000,"largest_free_block":65536,"tasks":17,"rssi":-60,"ip":"192.0.2.20",)"
      R"("time_synced":true,"crash":{"task":"unit1","pc":"0x400d1234",)"
      R"("backtrace":["0x400d1234","0x40081f00"],"backtrace_complete":true,"size":12345}})");

  const auto logs = call(Method::kGet, "/api/diag/logs", admin);
  EXPECT_EQ(logs.status, 200);
  EXPECT_EQ(logs.contentType, "text/plain; charset=utf-8");
  EXPECT_EQ(logs.body, "I (10) atrea: hello\n");

  EXPECT_EQ(call(Method::kDelete, "/api/diag/coredump", admin).status, 204);
  EXPECT_EQ(call(Method::kDelete, "/api/diag/coredump", admin).status, 404);
  EXPECT_NE(call(Method::kGet, "/api/diag", admin).body.find(R"("crash":null)"), std::string::npos);
  EXPECT_EQ(call(Method::kPost, "/api/diag/logs", admin).status, 405);
  EXPECT_EQ(call(Method::kGet, "/api/diag/other", admin).status, 404);
}

class FakeTls final : public TlsHandler {
 public:
  bool current(crypto::CertInfo& info) override {
    info = crypto::CertInfo{};
    std::snprintf(info.subject.data(), info.subject.size(), "%s", "CN=atrea.local");      // NOLINT
    std::snprintf(info.issuer.data(), info.issuer.size(), "%s", issuer.c_str());          // NOLINT
    std::snprintf(info.names.data(), info.names.size(), "%s", "atrea.local, 192.0.2.5");  // NOLINT
    std::snprintf(info.notAfter.data(), info.notAfter.size(), "%s",
                  "2029-04-07 00:00:00");  // NOLINT
    info.selfSigned = issuer == "CN=atrea.local";
    return true;
  }
  std::size_t csr(char* out, std::size_t capacity) override {
    constexpr std::string_view kCsr = "-----BEGIN CERTIFICATE REQUEST-----\nMIIB\n";
    std::memcpy(out, kCsr.data(), std::min(kCsr.size(), capacity));
    return std::min(kCsr.size(), capacity);
  }
  crypto::CertProblem install(std::string_view pem) override {
    if (pem.find("good") == std::string_view::npos) {
      return crypto::CertProblem::kKeyMismatch;
    }
    issuer = "CN=Atrea local CA";
    return crypto::CertProblem::kNone;
  }
  bool restoreSelfSigned() override {
    issuer = "CN=atrea.local";
    return true;
  }
  std::string issuer = "CN=atrea.local";
};

TEST_F(SettingsTest, CertificateRequestAndInstall) {
  const std::string admin = loginCookie();
  EXPECT_EQ(call(Method::kGet, "/api/tls", admin).status, 503);  // no handler yet
  FakeTls tls;
  api.setTls(&tls);

  const auto info = call(Method::kGet, "/api/tls", admin);
  ASSERT_EQ(info.status, 200);
  EXPECT_NE(info.body.find(R"("self_signed":true)"), std::string::npos) << info.body;
  EXPECT_NE(info.body.find(R"("names":"atrea.local, 192.0.2.5")"), std::string::npos);

  const auto csr = call(Method::kGet, "/api/tls/csr", admin);
  EXPECT_EQ(csr.status, 200);
  EXPECT_EQ(csr.contentType, "application/pkcs10");
  EXPECT_EQ(csr.body.rfind("-----BEGIN CERTIFICATE REQUEST-----", 0), 0U);

  const auto refused = call(Method::kPut, "/api/tls/certificate", admin, "-----BEGIN bad");
  EXPECT_EQ(refused.status, 400);
  EXPECT_NE(refused.body.find("another key"), std::string::npos);
  EXPECT_EQ(call(Method::kPut, "/api/tls/certificate", admin, "good", false).status, 403);  // CSRF
  const auto installed = call(Method::kPut, "/api/tls/certificate", admin, "good");
  EXPECT_EQ(installed.status, 202);
  EXPECT_EQ(installed.body, R"({"restart_in_s":3})");
  EXPECT_NE(call(Method::kGet, "/api/tls", admin).body.find(R"("self_signed":false)"),
            std::string::npos);
  EXPECT_EQ(call(Method::kDelete, "/api/tls/certificate", admin).status, 202);
  EXPECT_EQ(tls.issuer, "CN=atrea.local");
  EXPECT_EQ(call(Method::kPost, "/api/tls/csr", admin).status, 405);
  EXPECT_EQ(call(Method::kGet, "/api/tls/other", admin).status, 404);
}

TEST(Timezone, AcceptsPosixTzStrings) {
  for (const char* tz : {"UTC0", "EET-2EEST,M3.5.0/3,M10.5.0/4", "<+0330>-3:30", "CET-1CEST"}) {
    EXPECT_TRUE(validTimezone(tz)) << tz;
  }
  for (const char* tz : {"", "Europe/Bucharest x", "1UTC", "EET;reboot", "EET\n",
                         "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"}) {
    EXPECT_FALSE(validTimezone(tz)) << tz;
  }
}

TEST_F(ApiTest, SettingsAnswer503WithoutAHandler) {
  const std::string admin = loginCookie();
  EXPECT_EQ(call(Method::kGet, "/api/users", admin).status, 503);
  EXPECT_EQ(call(Method::kGet, "/api/config", admin).status, 503);
}

TEST_F(SettingsTest, StreamedRoutesNeedAnAdminAndTheCsrfHeaderToChangeState) {
  auto authorize = [this](std::string_view cookie, bool csrf, Method method = Method::kPost) {
    std::vector<char> buffer(1024);
    Response res(buffer.data(), buffer.size());
    Request req;
    req.method = method;
    req.path = "/api/ota";
    req.cookieHeader = cookie;
    req.requestedWith = csrf ? kCsrfHeaderValue : "";
    req.nowS = 1000;
    const bool ok = api.authorizeAdminStream(req, res);
    return ok ? 0 : res.status;
  };
  const std::string admin = loginCookie();
  const std::string viewer = loginCookie("guest", kViewerPass);
  EXPECT_EQ(authorize(admin, true), 0);
  EXPECT_EQ(authorize(admin, false), 403);
  EXPECT_EQ(authorize(viewer, true), 403);
  EXPECT_EQ(authorize("", true), 401);
  EXPECT_EQ(authorize("sid=forged", true), 401);
  EXPECT_EQ(authorize(admin, false, Method::kGet), 0);  // downloads come from plain links
  EXPECT_EQ(authorize(viewer, false, Method::kGet), 403);
  class NoSetup final : public SetupHandler {
    std::size_t scan(WifiNetwork* /*out*/, std::size_t /*max*/) override { return 0; }
    bool submit(const SetupConfig& /*c*/, uint32_t& /*r*/) override { return false; }
    SetupConfirmation::Status confirmation() override { return {}; }
    SetupSaved saved() override { return {}; }
  } setup;
  api.enableSetup(&setup, true);  // Wi-Fi fallback: no updates
  EXPECT_EQ(authorize(admin, true), 409);
}

// ----- role matrix -----------------------------------------------------------------------------

enum class Need : uint8_t { kSession, kAdmin };

struct Route {
  Method method;
  const char* path;
  const char* body;
  Need need;
};

// Every route behind sign-in, with a body that would succeed. A viewer must get 403 on admin
// routes and never a success; nobody gets past 401 without a session.
constexpr Route kRoutes[] = {
    {Method::kGet, "/api/me", "", Need::kSession},
    {Method::kGet, "/api/units", "", Need::kSession},
    {Method::kGet, "/api/units/1", "", Need::kSession},
    {Method::kGet, "/api/health", "", Need::kSession},
    {Method::kGet, "/api/users", "", Need::kAdmin},
    {Method::kPost, "/api/users",
     R"({"username":"new1","password":"long enough phrase","role":"admin"})", Need::kAdmin},
    {Method::kPut, "/api/users/guest/password", R"({"password":"a brand new phrase"})",
     Need::kAdmin},
    {Method::kDelete, "/api/users/guest", "", Need::kAdmin},
    {Method::kGet, "/api/config", "", Need::kAdmin},
    {Method::kPut, "/api/config", R"({"units":[{"host":"192.0.2.10"},{"host":""}]})", Need::kAdmin},
};

TEST_F(SettingsTest, RoleMatrix) {
  FakeDiagnostics diag;
  api.setDiagnostics(&diag);
  FakeTls tls;
  api.setTls(&tls);
  for (const Route& r : kRoutes) {
    SCOPED_TRACE(r.path);
    EXPECT_EQ(call(r.method, r.path, {}, r.body).status, 401);
    EXPECT_EQ(call(r.method, r.path, "sid=forged", r.body).status, 401);

    const std::string viewer = loginCookie("guest", kViewerPass);
    const int asViewer = call(r.method, r.path, viewer, r.body).status;
    if (r.need == Need::kAdmin) {
      EXPECT_EQ(asViewer, 403);
    } else {
      EXPECT_LT(asViewer, 300);
    }
  }
  // Admin last: some of these change the accounts (the viewer is deleted at the end).
  const std::string admin = loginCookie();
  for (const Route& r : kRoutes) {
    SCOPED_TRACE(r.path);
    EXPECT_LT(call(r.method, r.path, admin, r.body).status, 300);
  }
  EXPECT_EQ(users.find("guest"), nullptr);
}

}  // namespace
}  // namespace atrea::webapi
