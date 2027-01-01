// SPDX-License-Identifier: Apache-2.0
//
// Decoded state of one RD5 unit (docs/03-firmware-design.md#state-model).
#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <optional>

#include "atrea/modbus/codec.hpp"
#include "atrea/poll/batches.hpp"
#include "atrea/rd5/registers.hpp"
#include "atrea/rd5/temperature.hpp"

namespace atrea::model {

inline constexpr std::size_t kParameterCount = 4;  // power, mode, temperature, zone
inline constexpr std::size_t kAlarmSlots = rd5::kAlarmLast - rd5::kAlarmFirst + 1;

enum class Sensor : uint8_t { kOutdoor, kSupply, kExtract, kExhaust, kIndoor };
inline constexpr std::size_t kSensorCount = 5;

struct Control {
  std::array<rd5::ControlSource, kParameterCount> sources{};
  uint16_t power = 0;  // meaning depends on Config::fanControl (see docs/04 "Power values")
  rd5::Mode mode = rd5::Mode::kOff;
  rd5::DeciCelsius temperature{0};
  rd5::Zone zone = rd5::Zone::kZone1;
};

struct Sensors {
  std::array<std::optional<rd5::DeciCelsius>, kSensorCount> temperatures{};
  std::optional<rd5::DeciCelsius> outdoorAverage;
};

struct Airflow {  // m3/h; all zero on units without flow measurement
  uint16_t supplyRequested = 0;
  uint16_t extractRequested = 0;
  uint16_t supplyActual = 0;
  uint16_t extractActual = 0;
};

struct Outputs {
  uint16_t m1Millivolts = 0;
  uint16_t m2Millivolts = 0;
  uint16_t heater = 0;  // H10203, > 0 means heating active
};

struct Config {
  uint16_t orientation = 0;
  uint16_t heater = 0;
  uint16_t cooler = 0;
  std::optional<rd5::FanControlMethod> fanControl;
  uint16_t temperatureControl = 0;
  bool vav = false;
  bool circulationVentilation = false;  // C10509
  bool circulationDamper = false;
  bool bypassFitted = false;
  uint16_t filterPeriodDays = 0;
};

struct Clock {
  uint16_t year = 0;
  uint8_t month = 0;
  uint8_t day = 0;
  uint8_t hour = 0;
  uint8_t minute = 0;
  uint8_t second = 0;
};

struct Link {
  bool online = false;
  uint32_t lastOkMs = 0;
  uint16_t consecutiveFailures = 0;
  modbus::Error lastError = modbus::Error::kNone;
  uint8_t lastExceptionCode = 0;
};

struct UnitState {
  Control control;
  Sensors sensors;
  std::optional<rd5::Season> season;
  Airflow airflow;
  Outputs outputs;
  Config config;
  Clock clock;
  std::bitset<kAlarmSlots> alarms;
  Link link;
  std::array<std::optional<uint32_t>, poll::kBatchCount> updatedAtMs{};
  uint32_t decodeErrors = 0;  // values outside documented ranges (kept previous value)

  [[nodiscard]] bool hasData(poll::BatchId id) const {
    return updatedAtMs.at(poll::index(id)).has_value();
  }
  [[nodiscard]] bool alarmActive(uint16_t address) const;
  [[nodiscard]] std::optional<rd5::DeciCelsius> temperature(Sensor s) const {
    return sensors.temperatures.at(static_cast<std::size_t>(s));
  }
};

/// Number of consecutive failed requests after which a unit is reported offline.
inline constexpr uint16_t kOfflineAfterFailures = 3;

/// Applies the result of one poll batch. Returns true if any decoded value changed.
bool apply(UnitState& state, poll::BatchId id, const modbus::Response& response, uint32_t nowMs);

}  // namespace atrea::model
