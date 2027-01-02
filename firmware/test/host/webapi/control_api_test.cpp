// SPDX-License-Identifier: Apache-2.0
//
// Control routes (M4): requests are checked with WritePolicy against the latest state before
// they reach the unit task; only admins may change anything.
#include <gtest/gtest.h>

#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "api_fixture.hpp"
#include "cJSON.h"

namespace atrea::webapi {
namespace {

class FakeControl final : public ControlHandler {
 public:
  Submit submit(std::size_t unitIndex, const policy::ControlRequest& request, std::string_view user,
                uint32_t& jobId) override {
    if (busy) {
      return Submit::kBusy;
    }
    submitted.push_back({unitIndex, request, std::string(user)});
    jobId = ++lastId;
    last = policy::JobStatus{};
    last.id = jobId;
    last.state = policy::JobState::kRunning;
    last.request = request;
    std::memcpy(last.user.data(), user.data(), std::min(user.size(), last.user.size() - 1));
    return Submit::kQueued;
  }
  std::optional<policy::JobStatus> job(uint32_t id) override {
    return id == last.id && id != 0 ? std::optional<policy::JobStatus>(last) : std::nullopt;
  }
  std::size_t audit(policy::AuditEntry* out, std::size_t max) override {
    std::size_t n = 0;
    for (const auto& e : entries) {
      if (n < max) {
        out[n++] = e;  // NOLINT
      }
    }
    return n;
  }
  struct Call {
    std::size_t unit;
    policy::ControlRequest request;
    std::string user;
  };
  std::vector<Call> submitted;
  std::vector<policy::AuditEntry> entries;
  policy::JobStatus last;
  uint32_t lastId = 0;
  bool busy = false;
};

class ControlApiTest : public ApiTest {
 protected:
  ControlApiTest() {
    api.setControl(&control);
    auto& u = data.units[0];
    u.controlEnabled = true;
    for (auto id : {poll::BatchId::kConfig, poll::BatchId::kCoilConfig,
                    poll::BatchId::kCirculationDamper, poll::BatchId::kControl}) {
      u.state.updatedAtMs.at(poll::index(id)) = u.nowMs - 1000;
    }
    u.state.config.fanControl = rd5::FanControlMethod::kDirectSpeed;
    u.state.control.sources.fill(rd5::ControlSource::kManual);
  }
  FakeControl control;
};

TEST_F(ControlApiTest, AdminChangesPowerAndFollowsTheJob) {
  const std::string admin = loginCookie();
  const auto queued = call(Method::kPost, "/api/units/1/power", admin, R"({"value":60})");
  ASSERT_EQ(queued.status, 202) << queued.body;
  EXPECT_EQ(queued.body, R"({"job_id":1})");
  ASSERT_EQ(control.submitted.size(), 1U);
  EXPECT_EQ(control.submitted[0].unit, 0U);
  EXPECT_EQ(control.submitted[0].request.value, 60);
  EXPECT_EQ(control.submitted[0].user, "admin");

  const auto job = call(Method::kGet, "/api/jobs/1", admin);
  EXPECT_EQ(job.status, 200);
  EXPECT_EQ(job.body, R"({"id":1,"state":"running","action":"power","value":60,"previous":0,)"
                      R"("reason":"","user":"admin"})");
  EXPECT_EQ(call(Method::kGet, "/api/jobs/2", admin).status, 404);
  EXPECT_EQ(call(Method::kGet, "/api/jobs/x", admin).status, 404);
}

TEST_F(ControlApiTest, RefusalsComeFromThePolicyAtOnce) {
  const std::string admin = loginCookie();
  auto r = call(Method::kPost, "/api/units/1/power", admin, R"({"value":5})");
  EXPECT_EQ(r.status, 400);
  EXPECT_NE(r.body.find("isn't allowed"), std::string::npos);
  r = call(Method::kPost, "/api/units/1/mode", admin, R"({"value":"circulation"})");
  EXPECT_EQ(r.status, 400);  // no circulation damper
  r = call(Method::kPost, "/api/units/1/power", admin, R"({"value":35})");
  EXPECT_EQ(r.status, 200);  // already in effect: nothing to do
  EXPECT_NE(r.body.find("already set"), std::string::npos);
  data.units[0].controlEnabled = false;
  r = call(Method::kPost, "/api/units/1/power", admin, R"({"value":60})");
  EXPECT_EQ(r.status, 409);
  EXPECT_NE(r.body.find("switched off"), std::string::npos);
  data.units[0].controlEnabled = true;
  data.units[0].state.link.online = false;
  EXPECT_EQ(call(Method::kPost, "/api/units/1/power", admin, R"({"value":60})").status, 409);
  EXPECT_TRUE(control.submitted.empty());
}

TEST_F(ControlApiTest, ParsesEveryAction) {
  const std::string admin = loginCookie();
  EXPECT_EQ(call(Method::kPost, "/api/units/1/mode", admin, R"({"value":"off"})").status, 202);
  EXPECT_EQ(call(Method::kPost, "/api/units/1/control-source", admin,
                 R"({"parameter":"mode","source":"schedule"})")
                .status,
            202);
  EXPECT_EQ(call(Method::kPost, "/api/units/1/filter-reset", admin).status, 202);
  EXPECT_EQ(call(Method::kPost, "/api/units/1/alarm-reset", admin).status, 202);
  ASSERT_EQ(control.submitted.size(), 4U);
  EXPECT_EQ(control.submitted[0].request.action, policy::Action::kSetMode);
  EXPECT_EQ(control.submitted[0].request.value, 0);
  EXPECT_EQ(control.submitted[1].request.action, policy::Action::kSetSource);
  EXPECT_EQ(control.submitted[1].request.parameter, policy::Parameter::kMode);
  EXPECT_EQ(control.submitted[1].request.value, 1);
  EXPECT_EQ(control.submitted[2].request.action, policy::Action::kResetFilter);
  EXPECT_EQ(control.submitted[3].request.action, policy::Action::kResetAlarms);

  for (const char* bad :
       {R"({"value":"60"})", R"({"value":60.5})", R"({})", "not json", R"({"value":-1})"}) {
    EXPECT_EQ(call(Method::kPost, "/api/units/1/power", admin, bad).status, 400) << bad;
  }
  EXPECT_EQ(call(Method::kPost, "/api/units/1/mode", admin, R"({"value":"turbo"})").status, 400);
  EXPECT_EQ(call(Method::kPost, "/api/units/1/control-source", admin,
                 R"({"parameter":"temperature","source":"manual"})")
                .status,
            400);
  EXPECT_EQ(call(Method::kPost, "/api/units/1/control-source", admin,
                 R"({"parameter":"power","source":"temporary"})")
                .status,
            400);
  EXPECT_EQ(call(Method::kPost, "/api/units/1/speed", admin, "{}").status, 404);
  EXPECT_EQ(call(Method::kPost, "/api/units/3/power", admin, R"({"value":60})").status, 404);
  EXPECT_EQ(call(Method::kGet, "/api/units/1/power", admin).status, 405);
}

TEST_F(ControlApiTest, TimedChangesNeedTheSchedule) {
  const std::string admin = loginCookie();
  // Manual: a timed change can't end by handing back to the schedule.
  auto r = call(Method::kPost, "/api/units/1/power", admin, R"({"value":60,"duration_min":30})");
  EXPECT_EQ(r.status, 409);
  EXPECT_NE(r.body.find("needs the setting on the unit's schedule"), std::string::npos);
  data.units[0].state.control.sources.fill(rd5::ControlSource::kSchedule);
  r = call(Method::kPost, "/api/units/1/power", admin, R"({"value":60,"duration_min":30})");
  EXPECT_EQ(r.status, 202) << r.body;
  ASSERT_EQ(control.submitted.size(), 1U);
  EXPECT_EQ(control.submitted[0].request.durationMin, 30);
  for (const char* bad : {R"({"value":60,"duration_min":0})", R"({"value":60,"duration_min":721})",
                          R"({"value":60,"duration_min":"1h"})"}) {
    EXPECT_EQ(call(Method::kPost, "/api/units/1/power", admin, bad).status, 400) << bad;
  }
  EXPECT_EQ(call(Method::kPost, "/api/units/1/mode", admin, R"({"value":"off","duration_min":60})")
                .status,
            202);
}

TEST_F(ControlApiTest, UnitJsonShowsTimersClockDriftAndAddress) {
  const std::string admin = loginCookie();
  data.units[0].host = "192.0.2.10";
  data.units[0].overrideRemainingS = {1790, 0};
  data.units[0].clockDriftS = -300;
  const auto body = call(Method::kGet, "/api/units/1", admin).body;
  EXPECT_NE(
      body.find(
          R"("host":"192.0.2.10","controller_schedule":false,"overrides":{"power":1790,"mode":null},)"
          R"("clock_drift_s":-300)"),
      std::string::npos)
      << body;
  EXPECT_NE(call(Method::kGet, "/api/units/2", admin).body.find(R"("clock_drift_s":null)"),
            std::string::npos);
  EXPECT_NE(call(Method::kGet, "/api/health", admin).body.find(R"("schedule_mode":"unit")"),
            std::string::npos);
}

TEST_F(ControlApiTest, InModeATheControllerOwnsTheSources) {
  const std::string admin = loginCookie();
  data.units[0].controllerSchedule = true;  // units are on Manual, held by the controller
  EXPECT_EQ(call(Method::kPost, "/api/units/1/control-source", admin,
                 R"({"parameter":"power","source":"schedule"})")
                .status,
            409);
  // A timed change is fine on Manual here: the controller's programme returns afterwards.
  EXPECT_EQ(
      call(Method::kPost, "/api/units/1/power", admin, R"({"value":60,"duration_min":30})").status,
      202);
}

TEST_F(ControlApiTest, OneChangeAtATimePerUnit) {
  const std::string admin = loginCookie();
  control.busy = true;
  const auto r = call(Method::kPost, "/api/units/1/power", admin, R"({"value":60})");
  EXPECT_EQ(r.status, 409);
  EXPECT_NE(r.body.find("in progress"), std::string::npos);
}

TEST_F(ControlApiTest, ViewersCanWatchButNotChange) {
  const std::string viewer = loginCookie("guest", "another good phrase");
  EXPECT_EQ(call(Method::kPost, "/api/units/1/power", viewer, R"({"value":60})").status, 403);
  EXPECT_EQ(call(Method::kPost, "/api/units/1/filter-reset", viewer).status, 403);
  EXPECT_EQ(call(Method::kGet, "/api/audit", viewer).status, 403);
  EXPECT_EQ(call(Method::kPost, "/api/units/1/power", {}, R"({"value":60})").status, 401);
  EXPECT_EQ(call(Method::kPost, "/api/units/1/power", viewer, R"({"value":60})", false).status,
            403);  // CSRF first
  EXPECT_TRUE(control.submitted.empty());
}

TEST_F(ControlApiTest, UnitJsonOffersOnlyWhatThePolicyAllows) {
  const std::string admin = loginCookie();
  const auto unit = call(Method::kGet, "/api/units/1", admin);
  ASSERT_EQ(unit.status, 200);
  EXPECT_NE(unit.body.find(R"("controls":{"enabled":true,"power":{"kind":"percent","min":12,)"
                           R"("max":100},"modes":["off","automatic","ventilation",)"
                           R"("disbalance","overpressure"]})"),
            std::string::npos)
      << unit.body;
  // Unit 2 hasn't been configured yet: no controls offered.
  EXPECT_NE(call(Method::kGet, "/api/units/2", admin).body.find(R"("controls":null)"),
            std::string::npos);
}

TEST_F(ControlApiTest, AuditLogForAdmins) {
  const std::string admin = loginCookie();
  policy::AuditEntry e;
  e.epochS = 1'800'000'000;
  std::memcpy(e.user.data(), "admin", 5);
  e.unit = 1;
  e.action = static_cast<uint8_t>(policy::Action::kSetPower);
  e.value = 60;
  e.previous = 35;
  e.result = static_cast<uint8_t>(policy::JobState::kSucceeded);
  control.entries.push_back(e);
  EXPECT_EQ(call(Method::kGet, "/api/audit", admin).body,
            R"({"entries":[{"time":1800000000,"uptime_s":0,"user":"admin","unit":1,)"
            R"("action":"power","value":60,"previous":35,"result":"succeeded"}]})");
}

TEST_F(ApiTest, ControlAnswers503WithoutAHandler) {
  const std::string admin = loginCookie();
  EXPECT_EQ(call(Method::kPost, "/api/units/1/power", admin, R"({"value":60})").status, 503);
  EXPECT_EQ(call(Method::kGet, "/api/jobs/1", admin).status, 503);
}

}  // namespace
}  // namespace atrea::webapi
