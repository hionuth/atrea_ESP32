// SPDX-License-Identifier: Apache-2.0
//
// Thread-safe copy of each unit's latest state, written by the unit tasks and read by the
// status loop (and, later, the HTTP/WebSocket server).
#pragma once

#include <array>
#include <cstdint>

#include "atrea/model/unit_state.hpp"
#include "atrea/platform/config_store.hpp"

namespace atrea::platform {

struct UnitSnapshot {
  bool enabled = false;
  uint32_t revision = 0;
  model::UnitState state;
  std::array<uint32_t, 2> overrideUntilMs{};  // timed changes of power, mode (M5); 0 = none
};

void initStateStore();
void publish(std::size_t unit, uint32_t revision, const model::UnitState& state);
void markEnabled(std::size_t unit, bool enabled);
/// When the unit's timed changes end (uptime ms, same clock as the state; 0 = none).
void publishOverrides(std::size_t unit, const std::array<uint32_t, 2>& untilMs);
[[nodiscard]] UnitSnapshot snapshot(std::size_t unit);

}  // namespace atrea::platform
