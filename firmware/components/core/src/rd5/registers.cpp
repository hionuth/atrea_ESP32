// SPDX-License-Identifier: Apache-2.0
#include "atrea/rd5/registers.hpp"

namespace atrea::rd5 {

std::optional<ControlSource> toControlSource(uint16_t raw) {
  if (raw > 2) {
    return std::nullopt;
  }
  return static_cast<ControlSource>(raw);
}

std::optional<Mode> toMode(uint16_t raw) {
  if (raw > 7) {
    return std::nullopt;
  }
  return static_cast<Mode>(raw);
}

std::optional<Zone> toZone(uint16_t raw) {
  if (raw > 2) {
    return std::nullopt;
  }
  return static_cast<Zone>(raw);
}

std::optional<Season> toSeason(uint16_t raw) {
  if (raw > 1) {
    return std::nullopt;
  }
  return static_cast<Season>(raw);
}

std::optional<FanControlMethod> toFanControlMethod(uint16_t raw) {
  if (raw > 4) {
    return std::nullopt;
  }
  return static_cast<FanControlMethod>(raw);
}

const char* toString(ControlSource v) {
  switch (v) {
    case ControlSource::kManual:
      return "manual";
    case ControlSource::kSchedule:
      return "schedule";
    case ControlSource::kTemporary:
      return "temporary";
  }
  return "unknown";
}

const char* toString(Mode v) {
  switch (v) {
    case Mode::kOff:
      return "off";
    case Mode::kAutomatic:
      return "automatic";
    case Mode::kVentilation:
      return "ventilation";
    case Mode::kCirculationVentilation:
      return "circulation+ventilation";
    case Mode::kCirculation:
      return "circulation";
    case Mode::kNightPrecooling:
      return "night-precooling";
    case Mode::kDisbalance:
      return "disbalance";
    case Mode::kOverpressure:
      return "overpressure";
  }
  return "unknown";
}

const char* toString(Zone v) {
  switch (v) {
    case Zone::kZone1:
      return "zone1";
    case Zone::kZone2:
      return "zone2";
    case Zone::kBoth:
      return "both";
  }
  return "unknown";
}

const char* toString(Season v) {
  switch (v) {
    case Season::kHeating:
      return "heating";
    case Season::kNonHeating:
      return "non-heating";
  }
  return "unknown";
}

const char* toString(FanControlMethod v) {
  switch (v) {
    case FanControlMethod::kDirectSpeed:
      return "direct-speed";
    case FanControlMethod::kConstantFlow:
      return "constant-flow";
    case FanControlMethod::kConstantPressure:
      return "constant-pressure";
    case FanControlMethod::kExternal:
      return "external";
    case FanControlMethod::kConstantFlowR5:
      return "constant-flow-r5";
  }
  return "unknown";
}

}  // namespace atrea::rd5
