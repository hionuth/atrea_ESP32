// SPDX-License-Identifier: Apache-2.0
//
// Polls one unit: owns the planner and the decoded state, and backs off while the unit is
// unreachable. The device task just calls step() and sleeps for the returned time.
#pragma once

#include <cstdint>

#include "atrea/app/modbus_client.hpp"
#include "atrea/model/unit_state.hpp"
#include "atrea/poll/planner.hpp"

namespace atrea::app {

class UnitMonitor {
 public:
  static constexpr uint32_t kMinBackoffMs = 1000;
  static constexpr uint32_t kMaxBackoffMs = 60000;

  explicit UnitMonitor(ModbusReader& reader,
                       uint32_t spacingMs = poll::PollPlanner::kDefaultSpacingMs);

  /// Starts polling from scratch (call once at start-up).
  void start(uint32_t nowMs);

  /// Runs at most one batch. Returns how long to wait before calling again (ms).
  uint32_t step(uint32_t nowMs);

  [[nodiscard]] const model::UnitState& state() const { return state_; }

  /// Increments whenever the decoded state changes; lets publishers skip unchanged state.
  [[nodiscard]] uint32_t revision() const { return revision_; }

  /// Backoff after `failures` consecutive transport failures: 1 s doubling up to 60 s.
  [[nodiscard]] static uint32_t backoffMs(uint16_t failures);

 private:
  ModbusReader* reader_;
  poll::PollPlanner planner_;
  model::UnitState state_;
  uint32_t revision_ = 0;
  uint32_t retryAtMs_ = 0;
  bool waitingToRetry_ = false;
  bool needsReset_ = true;
};

}  // namespace atrea::app
