// SPDX-License-Identifier: Apache-2.0
//
// Atrea RD5 Modbus register map (docs/04-modbus-interface.md). RD5 only, never aMotion.
#pragma once

#include <cstdint>
#include <optional>

namespace atrea::rd5 {

// Control (holding)
inline constexpr uint16_t kControlSourceBase = 10700;  // H10700..H10703: power, mode, temp, zone
inline constexpr uint16_t kInEffectBase = 10704;       // H10704..H10707
inline constexpr uint16_t kRequestBase = 10708;        // H10708..H10711 (write requests)

// Monitoring
inline constexpr uint16_t kTemperatureBase = 10211;  // I10211..I10215: ODA, SUP, ETA, EHA, IDA
inline constexpr uint16_t kSeason = 11401;           // I11401
inline constexpr uint16_t kOutdoorAverage = 11420;   // I11420
inline constexpr uint16_t kAirflowBase = 11600;      // I11600..I11603
inline constexpr uint16_t kFanOutputBase = 10200;    // H10200..H10205
inline constexpr uint16_t kClockBase = 0x0004;       // I0x0004..I0x0009
inline constexpr uint16_t kAlarmFirst = 11100;       // D11100..D11184
inline constexpr uint16_t kAlarmLast = 11184;

// Configuration (read-only for us, ADR-0006)
inline constexpr uint16_t kConfigBase = 10501;  // H10501..H10515 read as one batch
inline constexpr uint16_t kOrientation = 10501;
inline constexpr uint16_t kHeater = 10503;
inline constexpr uint16_t kCooler = 10507;
inline constexpr uint16_t kFanControlMethod = 10510;
inline constexpr uint16_t kTemperatureControl = 10515;
inline constexpr uint16_t kFilterPeriodDays = 10910;
inline constexpr uint16_t kCirculationDamper = 11700;
inline constexpr uint16_t kBypassFitted = 11800;
inline constexpr uint16_t kCoilConfigBase = 10508;  // C10508 VAV, C10509, C10510 T-ODA source

enum class ControlSource : uint8_t { kManual = 0, kSchedule = 1, kTemporary = 2 };

enum class Mode : uint8_t {
  kOff = 0,
  kAutomatic = 1,
  kVentilation = 2,
  kCirculationVentilation = 3,
  kCirculation = 4,
  kNightPrecooling = 5,
  kDisbalance = 6,
  kOverpressure = 7,
};

enum class Zone : uint8_t { kZone1 = 0, kZone2 = 1, kBoth = 2 };

enum class Season : uint8_t { kHeating = 0, kNonHeating = 1 };

enum class FanControlMethod : uint8_t {
  kDirectSpeed = 0,
  kConstantFlow = 1,
  kConstantPressure = 2,
  kExternal = 3,
  kConstantFlowR5 = 4,
};

[[nodiscard]] std::optional<ControlSource> toControlSource(uint16_t raw);
[[nodiscard]] std::optional<Mode> toMode(uint16_t raw);
[[nodiscard]] std::optional<Zone> toZone(uint16_t raw);
[[nodiscard]] std::optional<Season> toSeason(uint16_t raw);
[[nodiscard]] std::optional<FanControlMethod> toFanControlMethod(uint16_t raw);

[[nodiscard]] const char* toString(ControlSource v);
[[nodiscard]] const char* toString(Mode v);
[[nodiscard]] const char* toString(Zone v);
[[nodiscard]] const char* toString(Season v);
[[nodiscard]] const char* toString(FanControlMethod v);

}  // namespace atrea::rd5
