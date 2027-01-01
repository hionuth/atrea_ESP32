// SPDX-License-Identifier: Apache-2.0
//
// Shared fixture for the API tests: two accounts (admin, guest as viewer) and two fake units.
#pragma once

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

#include "atrea/webapi/api.hpp"

namespace atrea::webapi {

inline constexpr uint32_t kIterations = 10;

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

}  // namespace atrea::webapi
