// SPDX-License-Identifier: Apache-2.0
#include "atrea/model/unit_state.hpp"

namespace atrea::model {
namespace {

using poll::BatchId;

template <typename T>
bool assign(T& target, const T& value) {
  if (target == value) {
    return false;
  }
  target = value;
  return true;
}

// Assigns a decoded optional enum, counting out-of-range raw values as decode errors.
template <typename T>
bool assignDecoded(T& target, std::optional<T> decoded, uint32_t& errors) {
  if (!decoded) {
    ++errors;
    return false;
  }
  return assign(target, *decoded);
}

bool applyControl(UnitState& s, const modbus::Response& r) {
  bool changed = false;
  for (std::size_t i = 0; i < kParameterCount; ++i) {
    changed |= assignDecoded(s.control.sources.at(i), rd5::toControlSource(r.registers.at(i)),
                             s.decodeErrors);
  }
  changed |= assign(s.control.power, r.registers.at(4));
  changed |= assignDecoded(s.control.mode, rd5::toMode(r.registers.at(5)), s.decodeErrors);
  const uint16_t temperature = r.registers.at(6);
  if (temperature >= 100 && temperature <= 400) {
    changed |= assign(s.control.temperature, rd5::DeciCelsius{static_cast<int16_t>(temperature)});
  } else {
    ++s.decodeErrors;
  }
  changed |= assignDecoded(s.control.zone, rd5::toZone(r.registers.at(7)), s.decodeErrors);
  return changed;
}

bool applyTemperatures(UnitState& s, const modbus::Response& r) {
  bool changed = false;
  for (std::size_t i = 0; i < kSensorCount; ++i) {
    changed |= assign(s.sensors.temperatures.at(i), rd5::decodeTemperature(r.registers.at(i)));
  }
  return changed;
}

bool applySeason(UnitState& s, const modbus::Response& r) {
  // I11401 is the first register of the batch, I11420 the last.
  bool changed = false;
  const auto season = rd5::toSeason(r.registers.at(0));
  if (!season) {
    ++s.decodeErrors;
  }
  changed |= assign(s.season, season);
  changed |= assign(s.sensors.outdoorAverage,
                    rd5::decodeTemperature(r.registers.at(rd5::kOutdoorAverage - rd5::kSeason)));
  return changed;
}

bool applyAlarms(UnitState& s, const modbus::Response& r, uint16_t first) {
  bool changed = false;
  for (std::size_t i = 0; i < r.count; ++i) {
    const std::size_t slot = first - rd5::kAlarmFirst + i;
    if (slot < kAlarmSlots && s.alarms.test(slot) != r.bit(i)) {
      s.alarms.set(slot, r.bit(i));
      changed = true;
    }
  }
  return changed;
}

bool applyConfig(UnitState& s, const modbus::Response& r) {
  auto reg = [&r](uint16_t address) { return r.registers.at(address - rd5::kConfigBase); };
  bool changed = false;
  changed |= assign(s.config.orientation, reg(rd5::kOrientation));
  changed |= assign(s.config.heater, reg(rd5::kHeater));
  changed |= assign(s.config.cooler, reg(rd5::kCooler));
  const auto method = rd5::toFanControlMethod(reg(rd5::kFanControlMethod));
  if (!method) {
    ++s.decodeErrors;
  }
  changed |= assign(s.config.fanControl, method);
  changed |= assign(s.config.temperatureControl, reg(rd5::kTemperatureControl));
  return changed;
}

bool applyClock(UnitState& s, const modbus::Response& r) {
  const Clock c{r.registers.at(0),
                static_cast<uint8_t>(r.registers.at(1)),
                static_cast<uint8_t>(r.registers.at(2)),
                static_cast<uint8_t>(r.registers.at(3)),
                static_cast<uint8_t>(r.registers.at(4)),
                static_cast<uint8_t>(r.registers.at(5))};
  const bool changed = c.year != s.clock.year || c.month != s.clock.month || c.day != s.clock.day ||
                       c.hour != s.clock.hour || c.minute != s.clock.minute ||
                       c.second != s.clock.second;
  s.clock = c;
  return changed;
}

bool decode(UnitState& s, BatchId id, const modbus::Response& r) {
  switch (id) {
    case BatchId::kControl:
      return applyControl(s, r);
    case BatchId::kTemperatures:
      return applyTemperatures(s, r);
    case BatchId::kSeasonAndAverage:
      return applySeason(s, r);
    case BatchId::kAirflow: {
      bool changed = assign(s.airflow.supplyRequested, r.registers.at(0));
      changed |= assign(s.airflow.extractRequested, r.registers.at(1));
      changed |= assign(s.airflow.supplyActual, r.registers.at(2));
      changed |= assign(s.airflow.extractActual, r.registers.at(3));
      return changed;
    }
    case BatchId::kOutputs: {
      bool changed = assign(s.outputs.m1Millivolts, r.registers.at(0));
      changed |= assign(s.outputs.m2Millivolts, r.registers.at(1));
      changed |= assign(s.outputs.heater, r.registers.at(3));
      return changed;
    }
    case BatchId::kAlarmsA:
    case BatchId::kAlarmsB:
      return applyAlarms(s, r, poll::batch(id).address);
    case BatchId::kConfig:
      return applyConfig(s, r);
    case BatchId::kCoilConfig: {
      bool changed = assign(s.config.vav, r.bit(0));
      changed |= assign(s.config.circulationVentilation, r.bit(1));
      return changed;
    }
    case BatchId::kFilterPeriod:
      return assign(s.config.filterPeriodDays, r.registers.at(0));
    case BatchId::kCirculationDamper:
      return assign(s.config.circulationDamper, r.registers.at(0) == 1);
    case BatchId::kBypassFitted:
      return assign(s.config.bypassFitted, r.registers.at(0) == 1);
    case BatchId::kClock:
      return applyClock(s, r);
  }
  return false;
}

}  // namespace

bool UnitState::alarmActive(uint16_t address) const {
  if (address < rd5::kAlarmFirst || address > rd5::kAlarmLast) {
    return false;
  }
  return alarms.test(address - rd5::kAlarmFirst);
}

bool apply(UnitState& state, BatchId id, const modbus::Response& response, uint32_t nowMs) {
  if (!response.ok() || response.count != poll::batch(id).count) {
    const modbus::Error error = response.ok() ? modbus::Error::kBadByteCount : response.error;
    // Report a new failure reason even if the unit was never online (found on the device:
    // the status said "offline (ok)" because nothing was published).
    const bool reasonChanged =
        state.link.lastError != error || state.link.lastExceptionCode != response.exceptionCode;
    state.link.lastError = error;
    state.link.lastExceptionCode = response.exceptionCode;
    if (state.link.consecutiveFailures < UINT16_MAX) {
      ++state.link.consecutiveFailures;
    }
    const bool wasOnline = state.link.online;
    if (state.link.consecutiveFailures >= kOfflineAfterFailures) {
      state.link.online = false;
    }
    return reasonChanged || wasOnline != state.link.online;
  }
  const bool cameOnline = !state.link.online;
  state.link = Link{true, nowMs, 0, modbus::Error::kNone, 0};
  state.updatedAtMs.at(poll::index(id)) = nowMs;
  return decode(state, id, response) || cameOnline;
}

}  // namespace atrea::model
