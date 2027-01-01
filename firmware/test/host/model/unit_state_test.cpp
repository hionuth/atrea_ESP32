// SPDX-License-Identifier: Apache-2.0
#include "atrea/model/unit_state.hpp"

#include <gtest/gtest.h>

#include <initializer_list>

namespace atrea::model {
namespace {

using poll::BatchId;

modbus::Response registers(std::initializer_list<uint16_t> values) {
  modbus::Response r;
  for (uint16_t v : values) {
    r.registers.at(r.count++) = v;
  }
  return r;
}

modbus::Response bits(uint16_t count, std::initializer_list<uint16_t> set) {
  modbus::Response r;
  r.count = count;
  for (uint16_t i : set) {
    r.bits.at(i / 8) = static_cast<uint8_t>(r.bits.at(i / 8) | (1U << (i % 8)));
  }
  return r;
}

TEST(UnitState, DecodesControlFromWebUiReference) {
  UnitState s;
  EXPECT_TRUE(apply(s, BatchId::kControl, registers({1, 1, 1, 1, 35, 2, 240, 0}), 100));
  EXPECT_EQ(s.control.sources[0], rd5::ControlSource::kSchedule);
  EXPECT_EQ(s.control.power, 35);
  EXPECT_EQ(s.control.mode, rd5::Mode::kVentilation);
  EXPECT_EQ(s.control.temperature, rd5::DeciCelsius{240});
  EXPECT_EQ(s.control.zone, rd5::Zone::kZone1);
  EXPECT_TRUE(s.link.online);
  EXPECT_EQ(s.updatedAtMs[poll::index(BatchId::kControl)], 100U);
  EXPECT_FALSE(apply(s, BatchId::kControl, registers({1, 1, 1, 1, 35, 2, 240, 0}), 200));
}

TEST(UnitState, InvalidEnumKeepsPreviousValue) {
  UnitState s;
  (void)apply(s, BatchId::kControl, registers({1, 1, 1, 1, 35, 2, 240, 0}), 1);
  (void)apply(s, BatchId::kControl, registers({9, 1, 1, 1, 35, 42, 999, 7}), 2);
  EXPECT_EQ(s.control.sources[0], rd5::ControlSource::kSchedule);
  EXPECT_EQ(s.control.mode, rd5::Mode::kVentilation);
  EXPECT_EQ(s.control.temperature, rd5::DeciCelsius{240});
  EXPECT_EQ(s.decodeErrors, 4U);
}

TEST(UnitState, Temperatures) {
  UnitState s;
  (void)apply(s, BatchId::kTemperatures, registers({143, 204, 213, 65486, 2000}), 1);
  EXPECT_EQ(s.temperature(Sensor::kOutdoor), rd5::DeciCelsius{143});
  EXPECT_EQ(s.temperature(Sensor::kExhaust), rd5::DeciCelsius{-50});
  EXPECT_FALSE(s.temperature(Sensor::kIndoor).has_value());  // out of documented range
}

TEST(UnitState, SeasonAndOutdoorAverage) {
  UnitState s;
  modbus::Response r;
  r.count = 20;
  r.registers.at(0) = 1;     // I11401 non-heating
  r.registers.at(19) = 125;  // I11420 12.5 C
  (void)apply(s, BatchId::kSeasonAndAverage, r, 1);
  EXPECT_EQ(s.season, rd5::Season::kNonHeating);
  EXPECT_EQ(s.sensors.outdoorAverage, rd5::DeciCelsius{125});
}

TEST(UnitState, AlarmsMapToAddresses) {
  UnitState s;
  (void)apply(s, BatchId::kAlarmsA, bits(50, {22}), 1);  // D11122 clogged filter
  (void)apply(s, BatchId::kAlarmsB, bits(35, {33}), 1);  // D11183 filter interval
  EXPECT_TRUE(s.alarmActive(11122));
  EXPECT_TRUE(s.alarmActive(11183));
  EXPECT_FALSE(s.alarmActive(11100));
  EXPECT_EQ(s.alarms.count(), 2U);
  EXPECT_TRUE(apply(s, BatchId::kAlarmsA, bits(50, {}), 2));
  EXPECT_FALSE(s.alarmActive(11122));
}

TEST(UnitState, Configuration) {
  UnitState s;
  modbus::Response cfg;
  cfg.count = 15;           // H10501..H10515
  cfg.registers.at(0) = 1;  // orientation
  cfg.registers.at(9) = 0;  // H10510 direct speed
  (void)apply(s, BatchId::kConfig, cfg, 1);
  (void)apply(s, BatchId::kCoilConfig, bits(3, {}), 1);
  (void)apply(s, BatchId::kBypassFitted, registers({1}), 1);
  (void)apply(s, BatchId::kFilterPeriod, registers({180}), 1);
  EXPECT_EQ(s.config.orientation, 1);
  EXPECT_EQ(s.config.fanControl, rd5::FanControlMethod::kDirectSpeed);
  EXPECT_FALSE(s.config.vav);
  EXPECT_TRUE(s.config.bypassFitted);
  EXPECT_EQ(s.config.filterPeriodDays, 180);
}

TEST(UnitState, AirflowOutputsClockAndDamper) {
  UnitState s;
  EXPECT_TRUE(apply(s, BatchId::kAirflow, registers({120, 118, 121, 117}), 1));
  EXPECT_EQ(s.airflow.supplyActual, 121);
  EXPECT_EQ(s.airflow.extractRequested, 118);
  EXPECT_TRUE(apply(s, BatchId::kOutputs, registers({4800, 4800, 0, 0, 0, 0}), 1));
  EXPECT_EQ(s.outputs.m1Millivolts, 4800);
  EXPECT_TRUE(apply(s, BatchId::kClock, registers({2027, 1, 4, 12, 30, 15}), 1));
  EXPECT_EQ(s.clock.year, 2027);
  EXPECT_EQ(s.clock.minute, 30);
  EXPECT_FALSE(apply(s, BatchId::kClock, registers({2027, 1, 4, 12, 30, 15}), 2));
  EXPECT_TRUE(apply(s, BatchId::kCirculationDamper, registers({1}), 1));
  EXPECT_TRUE(s.config.circulationDamper);
  EXPECT_FALSE(s.alarmActive(10000));  // outside the alarm range
}

TEST(UnitState, InvalidSeasonAndFanMethodAreDecodeErrors) {
  UnitState s;
  modbus::Response season;
  season.count = 20;
  season.registers.at(0) = 7;
  (void)apply(s, BatchId::kSeasonAndAverage, season, 1);
  EXPECT_FALSE(s.season.has_value());
  modbus::Response cfg;
  cfg.count = 15;
  cfg.registers.at(9) = 9;  // H10510 out of range
  (void)apply(s, BatchId::kConfig, cfg, 1);
  EXPECT_FALSE(s.config.fanControl.has_value());
  EXPECT_EQ(s.decodeErrors, 2U);
}

TEST(UnitState, GoesOfflineAfterRepeatedFailures) {
  UnitState s;
  (void)apply(s, BatchId::kControl, registers({1, 1, 1, 1, 35, 2, 240, 0}), 1);
  modbus::Response timeout;
  timeout.error = modbus::Error::kTimeout;
  EXPECT_TRUE(apply(s, BatchId::kTemperatures, timeout, 2));   // new failure reason
  EXPECT_FALSE(apply(s, BatchId::kTemperatures, timeout, 3));  // same reason, still online
  EXPECT_TRUE(s.link.online);
  EXPECT_TRUE(apply(s, BatchId::kTemperatures, timeout, 4));  // third failure
  EXPECT_FALSE(s.link.online);
  EXPECT_EQ(s.link.lastError, modbus::Error::kTimeout);
  EXPECT_EQ(s.control.power, 35);  // last known values are kept
  EXPECT_TRUE(apply(s, BatchId::kControl, registers({1, 1, 1, 1, 35, 2, 240, 0}), 5));
  EXPECT_TRUE(s.link.online);
}

TEST(UnitState, FailureReasonIsReportedBeforeFirstContact) {
  UnitState s;  // never online
  modbus::Response refused;
  refused.error = modbus::Error::kDisconnected;
  EXPECT_TRUE(apply(s, BatchId::kConfig, refused, 1));
  EXPECT_EQ(s.link.lastError, modbus::Error::kDisconnected);
  EXPECT_FALSE(apply(s, BatchId::kConfig, refused, 2));
}

TEST(UnitState, WrongCountIsAFailure) {
  UnitState s;
  (void)apply(s, BatchId::kControl, registers({1, 1, 1}), 1);
  EXPECT_FALSE(s.hasData(BatchId::kControl));
  EXPECT_EQ(s.link.consecutiveFailures, 1);
}

}  // namespace
}  // namespace atrea::model
