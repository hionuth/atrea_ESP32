// SPDX-License-Identifier: Apache-2.0
//
// Poll batches per unit (docs/04-modbus-interface.md#poll-groups). Steady state uses about
// 10 of the 12 slots a minute that the RD5 5-second spacing rule allows.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "atrea/modbus/codec.hpp"

namespace atrea::poll {

enum class BatchId : uint8_t {
  kControl,            // G1  H10700 x8
  kTemperatures,       // G2  I10211 x5
  kSeasonAndAverage,   // G3  I11401 x20 (season .. averaged T-ODA)
  kAirflow,            // G3  I11600 x4
  kOutputs,            // G3  H10200 x6
  kAlarmsA,            // G4  D11100 x50
  kAlarmsB,            // G4  D11150 x35
  kConfig,             // G5  H10501 x15
  kCoilConfig,         // G5  C10508 x3
  kFilterPeriod,       // G5  H10910 x1
  kCirculationDamper,  // G5  H11700 x1
  kBypassFitted,       // G5  H11800 x1
  kClock,              // G5  I0x0004 x6
};

inline constexpr std::size_t kBatchCount = 13;

struct Batch {
  BatchId id;
  modbus::FunctionCode function;
  uint16_t address;
  uint16_t count;
  uint32_t intervalMs;
  const char* name;
};

[[nodiscard]] const Batch& batch(BatchId id);
[[nodiscard]] const std::array<Batch, kBatchCount>& allBatches();
[[nodiscard]] constexpr std::size_t index(BatchId id) { return static_cast<std::size_t>(id); }

}  // namespace atrea::poll
