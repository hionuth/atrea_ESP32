// SPDX-License-Identifier: Apache-2.0
//
// Polls one unit: owns the planner and the decoded state, and backs off while the unit is
// unreachable. The device task just calls step() and sleeps for the returned time.
#pragma once

#include <cstdint>

#include "atrea/app/modbus_client.hpp"
#include "atrea/model/unit_state.hpp"
#include "atrea/policy/control_job.hpp"
#include "atrea/policy/override_tracker.hpp"
#include "atrea/poll/planner.hpp"

namespace atrea::app {

class UnitMonitor {
 public:
  static constexpr uint32_t kMinBackoffMs = 1000;
  static constexpr uint32_t kMaxBackoffMs = 60000;

  explicit UnitMonitor(ModbusClient& client,
                       uint32_t spacingMs = poll::PollPlanner::kDefaultSpacingMs);

  /// Starts polling from scratch (call once at start-up).
  void start(uint32_t nowMs);

  /// Runs at most one Modbus transaction: a control job step if one is waiting, otherwise a
  /// poll batch. Returns how long to wait before calling again (ms).
  uint32_t step(uint32_t nowMs);

  /// Starts a control job (M4); false while another one runs. The job takes poll slots, so it
  /// keeps the batch-spacing rule.
  bool submit(uint32_t id, const policy::ControlRequest& request, const char* user,
              uint32_t nowMs) {
    return job_.start(id, request, user, nowMs);
  }
  [[nodiscard]] const policy::JobStatus& job() const { return job_.status(); }
  /// Seconds until a timed change of `parameter` is handed back to the schedule (0 = none).
  [[nodiscard]] uint32_t overrideRemainingS(policy::Parameter parameter, uint32_t nowMs) const {
    return overrides_.remainingS(parameter, nowMs);
  }
  /// Jobs the monitor starts itself (timed changes ending) use ids from here up.
  static constexpr uint32_t kOwnJobIds = 0x8000'0000U;
  /// The admin's "Allow control" setting; checked before every write.
  void setControlEnabled(bool enabled) { controlEnabled_ = enabled; }

  [[nodiscard]] const model::UnitState& state() const { return state_; }

  /// Increments whenever the decoded state changes; lets publishers skip unchanged state.
  [[nodiscard]] uint32_t revision() const { return revision_; }

  /// Backoff after `failures` consecutive transport failures: 1 s doubling up to 60 s.
  [[nodiscard]] static uint32_t backoffMs(uint16_t failures);

 private:
  ModbusClient* client_;
  poll::PollPlanner planner_;
  model::UnitState state_;
  uint32_t revision_ = 0;
  uint32_t retryAtMs_ = 0;
  bool waitingToRetry_ = false;
  bool needsReset_ = true;
  policy::ControlJob job_;
  policy::OverrideTracker overrides_;
  uint32_t nextOwnJobId_ = kOwnJobIds;
  policy::WriteBudget budget_;
  bool controlEnabled_ = false;
};

}  // namespace atrea::app
