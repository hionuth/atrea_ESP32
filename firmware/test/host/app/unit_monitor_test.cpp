// SPDX-License-Identifier: Apache-2.0
#include "atrea/app/unit_monitor.hpp"

#include <gtest/gtest.h>

#include <deque>
#include <vector>

namespace atrea::app {
namespace {

// Answers every read with zeros of the right size, unless a failure is queued.
class FakeReader final : public ModbusClient {
 public:
  modbus::Response read(modbus::FunctionCode function, uint16_t address, uint16_t count) override {
    calls.push_back({function, address, count});
    modbus::Response r;
    if (!failures.empty()) {
      r.error = failures.front();
      failures.pop_front();
      return r;
    }
    r.count = count;
    if (address == 10700) {  // control: schedule, 35 %, ventilation, 24.0 C, zone 1
      const uint16_t control[] = {1, 1, 1, 1, 35, 2, 240, 0};  // NOLINT
      for (std::size_t i = 0; i < 8; ++i) {
        r.registers.at(i) = control[i];  // NOLINT
      }
    }
    return r;
  }

  modbus::Response writeSingleRegister(uint16_t /*address*/, uint16_t /*value*/) override {
    ++writes;
    return {};
  }
  modbus::Response writeSingleCoil(uint16_t /*address*/, bool /*value*/) override {
    ++writes;
    return {};
  }
  int writes = 0;

  struct Call {
    modbus::FunctionCode function;
    uint16_t address;
    uint16_t count;
  };
  std::vector<Call> calls;
  std::deque<modbus::Error> failures;
};

TEST(UnitMonitor, PollsConfigurationFirstThenRespectsSpacing) {
  FakeReader reader;
  UnitMonitor m(reader);
  m.start(0);
  uint32_t wait = m.step(0);
  ASSERT_EQ(reader.calls.size(), 1U);
  EXPECT_EQ(reader.calls[0].address, 10501);  // configuration batch
  EXPECT_EQ(wait, poll::PollPlanner::kDefaultSpacingMs);
  EXPECT_EQ(m.step(1000), 4000U);  // slot not free yet: no request
  EXPECT_EQ(reader.calls.size(), 1U);
}

TEST(UnitMonitor, DecodesStateAndCountsRevisions) {
  FakeReader reader;
  UnitMonitor m(reader, 0);
  m.start(0);
  for (uint32_t t = 0; t < 20; ++t) {
    (void)m.step(t * 100);
  }
  EXPECT_TRUE(m.state().link.online);
  EXPECT_EQ(m.state().control.power, 35);
  EXPECT_GT(m.revision(), 0U);
  const uint32_t before = m.revision();
  (void)m.step(3'000'000);  // same data again: no change
  EXPECT_EQ(m.revision(), before);
}

TEST(UnitMonitor, BacksOffWhileUnreachableAndRereadsConfigAfterwards) {
  FakeReader reader;
  UnitMonitor m(reader, 0);
  m.start(0);
  reader.failures = {modbus::Error::kDisconnected, modbus::Error::kDisconnected,
                     modbus::Error::kTimeout};
  EXPECT_EQ(m.step(0), 1000U);   // 1st failure: 1 s
  EXPECT_EQ(m.step(500), 500U);  // still waiting, no request
  EXPECT_EQ(reader.calls.size(), 1U);
  EXPECT_EQ(m.step(1000), 2000U);  // 2nd failure: 2 s
  EXPECT_EQ(m.step(3000), 4000U);  // 3rd failure: 4 s, now offline
  EXPECT_FALSE(m.state().link.online);
  (void)m.step(7000);  // back: starts over with configuration
  EXPECT_EQ(reader.calls.back().address, 10501);
  EXPECT_TRUE(m.state().link.online);
}

TEST(UnitMonitor, ModbusExceptionDoesNotBackOff) {
  FakeReader reader;
  UnitMonitor m(reader, 0);
  m.start(0);
  reader.failures = {modbus::Error::kException};
  EXPECT_LT(m.step(0), 1000U);
  EXPECT_EQ(m.state().link.consecutiveFailures, 1);
}

TEST(UnitMonitor, BackoffCapsAtOneMinute) {
  EXPECT_EQ(UnitMonitor::backoffMs(0), 0U);
  EXPECT_EQ(UnitMonitor::backoffMs(1), 1000U);
  EXPECT_EQ(UnitMonitor::backoffMs(4), 8000U);
  EXPECT_EQ(UnitMonitor::backoffMs(7), 60000U);
  EXPECT_EQ(UnitMonitor::backoffMs(500), 60000U);
}

}  // namespace
}  // namespace atrea::app
