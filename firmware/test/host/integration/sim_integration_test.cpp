// SPDX-License-Identifier: Apache-2.0
//
// End-to-end: transport + codec + planner + model against tools/rd5-sim (ecv380 profile).
// CI starts the simulator with --strict-timing, so any spacing violation by the planner
// would come back as a Modbus "busy" exception and fail the test.
#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <string>
#include <thread>

#include "atrea/app/unit_monitor.hpp"
#include "atrea/model/unit_state.hpp"
#include "atrea/poll/planner.hpp"
#include "atrea/transport/modbus_tcp_client.hpp"

namespace atrea {
namespace {

uint32_t steadyMs() {
  return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now().time_since_epoch())
                                   .count());
}

uint16_t envPort() {
  const char* port = std::getenv("ATREA_SIM_PORT");  // NOLINT(concurrency-mt-unsafe)
  return port == nullptr ? 0 : static_cast<uint16_t>(std::stoi(port));
}

uint32_t envSpacing() {
  const char* spacing = std::getenv("ATREA_SIM_SPACING_MS");  // NOLINT(concurrency-mt-unsafe)
  return spacing == nullptr ? poll::PollPlanner::kDefaultSpacingMs
                            : static_cast<uint32_t>(std::stoul(spacing));
}

class SimIntegration : public ::testing::Test {
 protected:
  void SetUp() override {
    if (envPort() == 0) {
      GTEST_SKIP() << "ATREA_SIM_PORT not set; start tools/rd5-sim to run this test";
    }
    // The spacing rule is per unit: a previous test process may have just sent a batch.
    std::this_thread::sleep_for(std::chrono::milliseconds(envSpacing()));
  }
};

TEST_F(SimIntegration, PollsEveryBatchAndDecodesTheUnit) {
  transport::ModbusTcpClient client("127.0.0.1", envPort());
  app::UnitMonitor monitor(client, envSpacing());
  monitor.start(steadyMs());
  const auto& state = monitor.state();
  auto allPolled = [&state] {
    for (const auto& b : poll::allBatches()) {
      if (!state.hasData(b.id)) {
        return false;
      }
    }
    return true;
  };
  const uint32_t deadline = steadyMs() + 30U * envSpacing() + 5000U;
  while (!allPolled() && static_cast<int32_t>(deadline - steadyMs()) > 0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(monitor.step(steadyMs())));
  }
  ASSERT_TRUE(allPolled()) << "last error: " << modbus::toString(state.link.lastError)
                           << " exception " << static_cast<int>(state.link.lastExceptionCode);

  // ecv380 profile: on its weekly programme, Ventilation, 24.0 C requested, zone 1.
  for (auto source : state.control.sources) {
    EXPECT_EQ(source, rd5::ControlSource::kSchedule);
  }
  EXPECT_EQ(state.control.mode, rd5::Mode::kVentilation);
  EXPECT_EQ(state.control.temperature, rd5::DeciCelsius{240});
  EXPECT_EQ(state.control.zone, rd5::Zone::kZone1);
  EXPECT_TRUE(state.control.power == 30 || state.control.power == 35 || state.control.power == 50)
      << state.control.power;
  EXPECT_EQ(state.config.fanControl, rd5::FanControlMethod::kDirectSpeed);
  EXPECT_TRUE(state.config.bypassFitted);
  EXPECT_EQ(state.config.filterPeriodDays, 180);
  EXPECT_EQ(state.season, rd5::Season::kHeating);
  ASSERT_TRUE(state.temperature(model::Sensor::kIndoor).has_value());
  EXPECT_NEAR(state.temperature(model::Sensor::kIndoor)->celsius(), 21.0F, 0.3F);
  // Heat recovery: supply air sits between outdoor and extract air.
  EXPECT_LT(state.temperature(model::Sensor::kOutdoor)->tenths,
            state.temperature(model::Sensor::kSupply)->tenths);
  EXPECT_LT(state.temperature(model::Sensor::kSupply)->tenths,
            state.temperature(model::Sensor::kExtract)->tenths);
  EXPECT_GE(state.clock.year, 2026);
  EXPECT_TRUE(state.link.online);
  EXPECT_EQ(state.decodeErrors, 0U);
}

TEST_F(SimIntegration, ServiceRegisterWriteIsRefusedByTheSimulator) {
  // The firmware never does this (ADR-0006); this checks the simulator's guard and the
  // client's exception path without closing the connection.
  transport::ModbusTcpClient client("127.0.0.1", envPort());
  ASSERT_TRUE(client.connect());
  const auto response = client.writeSingleRegister(10510, 1);  // fan control method
  EXPECT_EQ(response.error, modbus::Error::kException);
  EXPECT_EQ(response.exceptionCode, 2);
  EXPECT_TRUE(client.connected());
}

// M4 end to end: the real client, monitor and control job against the simulated unit on its
// weekly programme. The change becomes Temporary and is confirmed by reading it back; handing
// power back to the schedule works; the batch-spacing rule holds throughout (CI checks the log).
TEST_F(SimIntegration, ControlJobsChangeTheUnitAndConfirmIt) {
  transport::ModbusTcpClient client("127.0.0.1", envPort());
  app::UnitMonitor monitor(client, envSpacing());
  monitor.setControlEnabled(true);
  monitor.start(steadyMs());
  const auto& state = monitor.state();
  auto ready = [&state] {
    return state.hasData(poll::BatchId::kConfig) && state.hasData(poll::BatchId::kCoilConfig) &&
           state.hasData(poll::BatchId::kCirculationDamper) &&
           state.hasData(poll::BatchId::kControl);
  };
  auto runUntilFinished = [&monitor](uint32_t id, const policy::ControlRequest& r) {
    EXPECT_TRUE(monitor.submit(id, r, "ci", steadyMs()));
    const uint32_t deadline = steadyMs() + policy::kJobDeadlineMs + 5000U;
    while (!monitor.job().finished() && static_cast<int32_t>(deadline - steadyMs()) > 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(monitor.step(steadyMs())));
    }
    return monitor.job();
  };
  const uint32_t deadline = steadyMs() + 30U * envSpacing() + 5000U;
  while (!ready() && static_cast<int32_t>(deadline - steadyMs()) > 0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(monitor.step(steadyMs())));
  }
  ASSERT_TRUE(ready());
  // Give the power back to the schedule first, in case an earlier run left it elsewhere.
  if (state.control.sources[0] != rd5::ControlSource::kSchedule) {
    runUntilFinished(1, {policy::Action::kSetSource, 1, policy::Parameter::kPower});
  }
  ASSERT_EQ(state.control.sources[0], rd5::ControlSource::kSchedule);

  const uint16_t target = state.control.power == 60 ? 70 : 60;
  auto job = runUntilFinished(2, {policy::Action::kSetPower, target, policy::Parameter::kPower});
  EXPECT_EQ(job.state, policy::JobState::kSucceeded) << job.reason;
  EXPECT_EQ(state.control.power, target);
  EXPECT_EQ(state.control.sources[0], rd5::ControlSource::kTemporary);

  job = runUntilFinished(3, {policy::Action::kSetSource, 1, policy::Parameter::kPower});
  EXPECT_EQ(job.state, policy::JobState::kSucceeded) << job.reason;
  EXPECT_EQ(state.control.sources[0], rd5::ControlSource::kSchedule);

  job = runUntilFinished(4, {policy::Action::kResetFilter, 0, policy::Parameter::kPower});
  EXPECT_EQ(job.state, policy::JobState::kSucceeded) << job.reason;

  job = runUntilFinished(5, {policy::Action::kSetPower, 5, policy::Parameter::kPower});
  EXPECT_EQ(job.state, policy::JobState::kRejected);  // below the 12 % minimum: never sent
}

TEST_F(SimIntegration, UnreachablePortReportsDisconnected) {
  transport::ModbusTcpClient client("127.0.0.1", 1, {500, 500, 1});
  const auto response = client.read(modbus::FunctionCode::kReadHoldingRegisters, 10700, 8);
  EXPECT_EQ(response.error, modbus::Error::kDisconnected);
}

}  // namespace
}  // namespace atrea
