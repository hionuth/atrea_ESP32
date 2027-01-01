// SPDX-License-Identifier: Apache-2.0
//
// Settings routes (users, own password, unit addresses) and the role matrix of the whole API.
#include <gtest/gtest.h>

#include <cstdio>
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
  SetupSaved current() override {
    SetupSaved s;
    std::snprintf(s.wifiSsid.data(), s.wifiSsid.size(), "%s", "HomeWiFi");  // NOLINT
    s.units = units;
    return s;
  }
  bool saveUnits(const std::array<SetupUnit, kSetupUnitCount>& u) override {
    units = u;
    ++unitSaves;
    return !failSaves;
  }
  UserStore stored;
  std::array<SetupUnit, kSetupUnitCount> units{};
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
  EXPECT_EQ(call(Method::kGet, "/api/config", admin).body,
            R"({"wifi":{"ssid":"HomeWiFi"},"units":[{"host":"192.0.2.10","port":502},)"
            R"({"host":"","port":502}]})");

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
}

TEST_F(ApiTest, SettingsAnswer503WithoutAHandler) {
  const std::string admin = loginCookie();
  EXPECT_EQ(call(Method::kGet, "/api/users", admin).status, 503);
  EXPECT_EQ(call(Method::kGet, "/api/config", admin).status, 503);
}

TEST_F(SettingsTest, FirmwareUploadNeedsAnAdminAndTheCsrfHeader) {
  auto authorize = [this](std::string_view cookie, bool csrf) {
    std::vector<char> buffer(1024);
    Response res(buffer.data(), buffer.size());
    Request req;
    req.method = Method::kPost;
    req.path = "/api/ota";
    req.cookieHeader = cookie;
    req.requestedWith = csrf ? kCsrfHeaderValue : "";
    req.nowS = 1000;
    const bool ok = api.authorizeUpload(req, res);
    return ok ? 0 : res.status;
  };
  const std::string admin = loginCookie();
  const std::string viewer = loginCookie("guest", kViewerPass);
  EXPECT_EQ(authorize(admin, true), 0);
  EXPECT_EQ(authorize(admin, false), 403);
  EXPECT_EQ(authorize(viewer, true), 403);
  EXPECT_EQ(authorize("", true), 401);
  EXPECT_EQ(authorize("sid=forged", true), 401);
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
