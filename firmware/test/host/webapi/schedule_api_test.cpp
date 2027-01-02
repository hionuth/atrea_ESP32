// SPDX-License-Identifier: Apache-2.0
#include <gtest/gtest.h>

#include <string>

#include "api_fixture.hpp"
#include "cJSON.h"

namespace atrea::webapi {
namespace {

class FakeSchedule final : public ScheduleHandler {
 public:
  schedule::ScheduleConfig config() override { return stored; }
  bool save(const schedule::ScheduleConfig& c) override {
    stored = c;
    ++saves;
    return true;
  }
  schedule::UnitScheduler::Status status(std::size_t unit) override {
    schedule::UnitScheduler::Status st;
    if (unit == 0 && stored.units.at(0).enabled) {
      st.running = true;
      st.season = rd5::Season::kHeating;
      st.active = schedule::ActivePoint{{390, 50, rd5::Mode::kVentilation}, 0, 0};
      st.next = schedule::ActivePoint{{480, 20, rd5::Mode::kVentilation}, 0, 0};
      st.override = schedule::UnitScheduler::Override::kApp;
      st.overrideRemainingS = 600;
    }
    return st;
  }
  schedule::ScheduleConfig stored;
  int saves = 0;
};

class ScheduleApiTest : public ApiTest {
 protected:
  ScheduleApiTest() { api.setSchedule(&schedule); }
  FakeSchedule schedule;
};

// Seven days; Monday has two switch points.
std::string week(const char* monday) { return std::string("[") + monday + ",[],[],[],[],[],[]]"; }

std::string body(const char* unit0Monday, const char* extra = "") {
  return std::string(R"({"season_source":"dates","manual_season":"heating",)") +
         R"("heating_from":"10-15","heating_to":"04-15",)" + extra + R"("units":[)" +
         R"({"enabled":true,"programs":{"heating":)" + week(unit0Monday) + R"(,"non-heating":)" +
         week("[]") + "}}," + R"({"enabled":false,"programs":{"heating":)" + week("[]") +
         R"(,"non-heating":)" + week("[]") + "}}]}";
}

TEST_F(ScheduleApiTest, AdminStoresProgrammesAndEveryoneReadsThem) {
  const std::string admin = loginCookie();
  const auto saved =
      call(Method::kPut, "/api/schedule", admin, body(R"([["06:30",50,2],["08:00",20,2]])"));
  ASSERT_EQ(saved.status, 200) << saved.body;
  EXPECT_EQ(schedule.saves, 1);
  EXPECT_EQ(schedule.stored.seasonSource, schedule::SeasonSource::kDates);
  EXPECT_EQ(schedule.stored.heatingFrom, 1015);
  const auto& monday = schedule.stored.units.at(0).programs.at(0).days.at(0);
  ASSERT_EQ(monday.count, 2);
  EXPECT_EQ(monday.points.at(1).minute, 480);
  EXPECT_EQ(monday.points.at(1).power, 20);

  const std::string viewer = loginCookie("guest", "another good phrase");
  const auto read = call(Method::kGet, "/api/schedule", viewer);
  ASSERT_EQ(read.status, 200);
  EXPECT_NE(read.body.find(R"("heating_from":"10-15","heating_to":"04-15")"), std::string::npos);
  EXPECT_NE(read.body.find(R"("heating":[[["06:30",50,2],["08:00",20,2]],[],[],[],[],[],[]])"),
            std::string::npos)
      << read.body;
  EXPECT_NE(read.body.find(R"("status":{"running":true,"waiting":"","season":"heating",)"
                           R"("active":{"weekday":0,"time":"06:30","power":50,"mode":2},)"
                           R"("next":{"weekday":0,"time":"08:00","power":20,"mode":2},)"
                           R"("override":"app","override_s":600})"),
            std::string::npos)
      << read.body;
  EXPECT_EQ(call(Method::kPut, "/api/schedule", viewer, body("[]")).status, 403);
  EXPECT_EQ(call(Method::kDelete, "/api/schedule", admin).status, 405);
}

TEST_F(ScheduleApiTest, RefusesInvalidProgrammes) {
  const std::string admin = loginCookie();
  struct Case {
    std::string body;
    const char* why;
  };
  const Case cases[] = {
      {body(R"([["08:00",20,2],["06:30",50,2]])"), "time order"},
      {body(R"([["25:00",20,2]])"), "switch point is"},
      {body(R"([["06:30",101,2]])"), "switch point is"},
      {body(R"([["06:30",50,9]])"), "unknown mode"},
      {body(R"([["06:30",50]])"), "switch point is"},
      {body(R"([["00:00",1,2],["01:00",1,2],["02:00",1,2],["03:00",1,2],["04:00",1,2],)"
            R"(["05:00",1,2],["06:00",1,2],["07:00",1,2],["08:00",1,2]])"),
       "at most 8"},
      {std::string(R"({"season_source":"moon"})"), "expected"},
      {"not json", "JSON"},
  };
  for (const Case& c : cases) {
    const auto r = call(Method::kPut, "/api/schedule", admin, c.body);
    EXPECT_EQ(r.status, 400) << c.body;
    EXPECT_NE(r.body.find(c.why), std::string::npos) << r.body;
  }
  EXPECT_EQ(schedule.saves, 0);
}

TEST_F(ScheduleApiTest, ChecksPowerAndModeAgainstAConfiguredUnit) {
  const std::string admin = loginCookie();
  auto& u = data.units[0];
  for (auto id :
       {poll::BatchId::kConfig, poll::BatchId::kCoilConfig, poll::BatchId::kCirculationDamper}) {
    u.state.updatedAtMs.at(poll::index(id)) = u.nowMs;
  }
  u.state.config.fanControl = rd5::FanControlMethod::kDirectSpeed;
  auto r = call(Method::kPut, "/api/schedule", admin, body(R"([["06:30",5,2]])"));
  EXPECT_EQ(r.status, 400);  // 5 % is below the 12 % minimum
  EXPECT_NE(r.body.find("fan control"), std::string::npos);
  r = call(Method::kPut, "/api/schedule", admin, body(R"([["06:30",50,4]])"));
  EXPECT_EQ(r.status, 400);  // circulation: no damper
  EXPECT_EQ(call(Method::kPut, "/api/schedule", admin, body(R"([["06:30",0,0]])")).status, 200);
}

TEST_F(ApiTest, ScheduleAnswers503WithoutAHandler) {
  EXPECT_EQ(call(Method::kGet, "/api/schedule", loginCookie()).status, 503);
}

}  // namespace
}  // namespace atrea::webapi
