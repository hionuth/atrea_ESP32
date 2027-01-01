// SPDX-License-Identifier: Apache-2.0
//
// RD5 alarms (A) and warnings (U), discrete inputs D11100..D11184.
// Source: Atrea "Modbus communication - RD5, aMotion" v04, chapter 3.1.3.
#pragma once

#include <cstddef>
#include <cstdint>

namespace atrea::rd5 {

enum class Severity : uint8_t { kAlarm, kWarning };

struct AlarmInfo {
  uint16_t address;
  Severity severity;
  const char* description;
};

/// Looks up a documented alarm; nullptr for addresses Atrea does not document.
[[nodiscard]] const AlarmInfo* findAlarm(uint16_t address);

/// Number of documented alarms (for iteration and tests).
[[nodiscard]] std::size_t alarmCount();
[[nodiscard]] const AlarmInfo& alarmAt(std::size_t index);

}  // namespace atrea::rd5
