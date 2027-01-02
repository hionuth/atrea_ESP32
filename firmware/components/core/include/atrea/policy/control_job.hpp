// SPDX-License-Identifier: Apache-2.0
//
// Runs one control request on one unit, one Modbus transaction per poll slot (docs/04 "Write
// procedure"):
//   set power or mode:  refresh control values -> check policy -> write the value ->
//                       if on schedule/temporary, write 2 (Temporary) to the source ->
//                       read back until the value is in effect (or the deadline passes)
//   set source:         check -> write the source -> read back
//   reset filter/alarm: check -> write the coil (the echo confirms it)
// Every write passes WritePolicy (ADR-0006) right before it is sent.
#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "atrea/app/modbus_client.hpp"
#include "atrea/model/unit_state.hpp"
#include "atrea/policy/write_policy.hpp"

namespace atrea::policy {

enum class JobState : uint8_t { kIdle, kRunning, kSucceeded, kFailed, kRejected };

[[nodiscard]] const char* toString(JobState state);
[[nodiscard]] const char* toString(Action action);

struct JobStatus {
  uint32_t id = 0;
  JobState state = JobState::kIdle;
  ControlRequest request;
  uint16_t previous = 0;    // value (or source) before the change, for the audit log
  const char* reason = "";  // why it failed or was rejected
  std::array<char, 32> user{};
  uint32_t startedMs = 0;
  uint32_t finishedMs = 0;
  [[nodiscard]] bool finished() const {
    return state == JobState::kSucceeded || state == JobState::kFailed ||
           state == JobState::kRejected;
  }
};

inline constexpr uint32_t kJobDeadlineMs = 90'000;  // read-back may wait out a forced state

class ControlJob {
 public:
  /// Starts a job; false if one is still running.
  bool start(uint32_t id, const ControlRequest& request, const char* user, uint32_t nowMs);

  /// True while the job needs a Modbus slot.
  [[nodiscard]] bool wantsSlot() const { return status_.state == JobState::kRunning; }

  /// Performs the next transaction. `state` is updated from every read; `controlEnabled` and
  /// `budget` feed the policy check before each write. Returns true when the job finished.
  bool step(app::ModbusClient& client, model::UnitState& state, WriteBudget& budget,
            bool controlEnabled, uint32_t nowMs);

  /// Fails a running job whose deadline passed (called even while the unit is unreachable).
  void expire(uint32_t nowMs);

  [[nodiscard]] const JobStatus& status() const { return status_; }

 private:
  enum class Step : uint8_t { kRefresh, kWriteValue, kWriteTemporary, kVerify, kWriteCoil };

  struct Context {
    app::ModbusClient* client = nullptr;
    model::UnitState* state = nullptr;
    WriteBudget* budget = nullptr;
    PolicyInputs inputs;
    uint32_t nowMs = 0;
  };

  bool finish(JobState state, const char* reason, uint32_t nowMs);
  std::optional<bool> gate(Verdict verdict, uint32_t nowMs);
  bool stepRefresh(const Context& ctx);
  bool stepWriteValue(const Context& ctx);
  bool stepWriteTemporary(const Context& ctx);
  bool stepWriteCoil(const Context& ctx);
  [[nodiscard]] bool inEffect(const model::UnitState& state) const;
  [[nodiscard]] uint16_t current(const model::UnitState& state) const;

  JobStatus status_;
  Step step_ = Step::kRefresh;
  bool needsTemporary_ = false;
};

}  // namespace atrea::policy
