// SPDX-License-Identifier: Apache-2.0
#include "atrea/policy/control_job.hpp"

#include <cstring>

#include "atrea/poll/batches.hpp"

namespace atrea::policy {
namespace {

int32_t diff(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b); }

constexpr uint16_t kTemporary = 2;

// Reads the control batch (sources and values in effect) into the state.
bool refresh(app::ModbusClient& client, model::UnitState& state, uint32_t nowMs) {
  const poll::Batch& b = poll::batch(poll::BatchId::kControl);
  const modbus::Response response = client.read(b.function, b.address, b.count);
  model::apply(state, poll::BatchId::kControl, response, nowMs);
  return response.ok();
}

}  // namespace

const char* toString(JobState s) {
  switch (s) {
    case JobState::kIdle:
      return "idle";
    case JobState::kRunning:
      return "running";
    case JobState::kSucceeded:
      return "succeeded";
    case JobState::kFailed:
      return "failed";
    case JobState::kRejected:
      return "rejected";
  }
  return "unknown";
}

const char* toString(Action a) {
  switch (a) {
    case Action::kSetPower:
      return "power";
    case Action::kSetMode:
      return "mode";
    case Action::kSetSource:
      return "control-source";
    case Action::kResetFilter:
      return "filter-reset";
    case Action::kResetAlarms:
      return "alarm-reset";
  }
  return "unknown";
}

bool ControlJob::start(uint32_t id, const ControlRequest& request, const char* user,
                       uint32_t nowMs) {
  if (status_.state == JobState::kRunning) {
    return false;
  }
  status_ = JobStatus{};
  status_.id = id;
  status_.state = JobState::kRunning;
  status_.request = request;
  status_.startedMs = nowMs;
  if (user != nullptr) {
    std::strncpy(status_.user.data(), user, status_.user.size() - 1);
  }
  const bool coil =
      request.action == Action::kResetFilter || request.action == Action::kResetAlarms;
  step_ = coil ? Step::kWriteCoil : Step::kRefresh;
  needsTemporary_ = false;
  return true;
}

bool ControlJob::finish(JobState state, const char* reason, uint32_t nowMs) {
  status_.state = state;
  status_.reason = reason;
  status_.finishedMs = nowMs;
  return true;
}

uint16_t ControlJob::current(const model::UnitState& state) const {
  const ControlRequest& r = status_.request;
  switch (r.action) {
    case Action::kSetPower:
      return state.control.power;
    case Action::kSetMode:
      return static_cast<uint16_t>(state.control.mode);
    case Action::kSetSource:
      return static_cast<uint16_t>(state.control.sources.at(static_cast<std::size_t>(r.parameter)));
    case Action::kResetFilter:
    case Action::kResetAlarms:
      return 0;
  }
  return 0;
}

bool ControlJob::inEffect(const model::UnitState& state) const {
  return current(state) == status_.request.value;
}

void ControlJob::expire(uint32_t nowMs) {
  if (status_.state == JobState::kRunning &&
      diff(nowMs, status_.startedMs) > static_cast<int32_t>(kJobDeadlineMs)) {
    finish(JobState::kFailed, "the unit didn't confirm the change in time", nowMs);
  }
}

bool ControlJob::step(app::ModbusClient& client, model::UnitState& state, WriteBudget& budget,
                      bool controlEnabled, uint32_t nowMs) {
  if (status_.state != JobState::kRunning) {
    return false;
  }
  if (diff(nowMs, status_.startedMs) > static_cast<int32_t>(kJobDeadlineMs)) {
    return finish(JobState::kFailed, "the unit didn't confirm the change in time", nowMs);
  }
  const Context ctx{&client, &state, &budget, {&state, nowMs, controlEnabled, &budget}, nowMs};
  switch (step_) {
    case Step::kRefresh:
      return stepRefresh(ctx);
    case Step::kWriteValue:
      return stepWriteValue(ctx);
    case Step::kWriteTemporary:
      return stepWriteTemporary(ctx);
    case Step::kVerify:
      if (refresh(client, state, nowMs) && inEffect(state)) {
        return finish(JobState::kSucceeded, "", nowMs);
      }
      return false;  // not confirmed yet (e.g. start-up or defrost): retry until the deadline
    case Step::kWriteCoil:
      return stepWriteCoil(ctx);
  }
  return false;
}

// Answers a policy verdict before a write: nullopt = go ahead; otherwise the step's result.
std::optional<bool> ControlJob::gate(Verdict v, uint32_t nowMs) {
  if (v == Verdict::kAllowed) {
    return std::nullopt;
  }
  if (v == Verdict::kRateLimited) {
    return false;  // written moments ago: wait for the register (within the deadline)
  }
  if (v == Verdict::kNoOp) {
    return finish(JobState::kSucceeded, toString(v), nowMs);
  }
  return finish(JobState::kRejected, toString(v), nowMs);
}

bool ControlJob::stepRefresh(const Context& ctx) {
  if (!refresh(*ctx.client, *ctx.state, ctx.nowMs)) {
    return finish(JobState::kFailed, "the unit didn't answer", ctx.nowMs);
  }
  status_.previous = current(*ctx.state);
  if (const auto result = gate(check(status_.request, ctx.inputs), ctx.nowMs)) {
    return *result;
  }
  const ControlRequest& r = status_.request;
  const auto param = static_cast<std::size_t>(r.action == Action::kSetMode ? 1 : 0);
  needsTemporary_ = r.action != Action::kSetSource &&
                    ctx.state->control.sources.at(param) != rd5::ControlSource::kManual;
  step_ = Step::kWriteValue;
  return false;
}

bool ControlJob::stepWriteValue(const Context& ctx) {
  const ControlRequest& r = status_.request;
  if (const auto result = gate(check(r, ctx.inputs), ctx.nowMs)) {  // again, right before writing
    return *result;
  }
  const uint16_t address = targetAddress(r);
  if (!registerAllowed(address)) {
    return finish(JobState::kRejected, "register not in the allow-list", ctx.nowMs);
  }
  const modbus::Response response = ctx.client->writeSingleRegister(address, r.value);
  ctx.budget->record(address, ctx.nowMs);
  if (!response.ok()) {
    return finish(JobState::kFailed, modbus::toString(response.error), ctx.nowMs);
  }
  step_ = needsTemporary_ ? Step::kWriteTemporary : Step::kVerify;
  return false;
}

// The unit runs this parameter from its schedule: make the new value a temporary override, which
// lasts until the schedule's next interval (docs/04 "Write procedure").
bool ControlJob::stepWriteTemporary(const Context& ctx) {
  const auto address = static_cast<uint16_t>(
      rd5::kControlSourceBase + (status_.request.action == Action::kSetMode ? 1U : 0U));
  if (!registerAllowed(address)) {
    return finish(JobState::kRejected, "register not in the allow-list", ctx.nowMs);
  }
  if (!ctx.budget->registerReady(address, ctx.nowMs)) {
    return false;  // wait for the next slot
  }
  if (!ctx.budget->budgetLeft(ctx.nowMs)) {
    return finish(JobState::kFailed, toString(Verdict::kBudgetExhausted), ctx.nowMs);
  }
  const modbus::Response response = ctx.client->writeSingleRegister(address, kTemporary);
  ctx.budget->record(address, ctx.nowMs);
  if (!response.ok()) {
    return finish(JobState::kFailed, modbus::toString(response.error), ctx.nowMs);
  }
  step_ = Step::kVerify;
  return false;
}

bool ControlJob::stepWriteCoil(const Context& ctx) {
  const ControlRequest& r = status_.request;
  if (const auto result = gate(check(r, ctx.inputs), ctx.nowMs)) {
    return *result;
  }
  const uint16_t address = targetAddress(r);
  if (!coilAllowed(address)) {
    return finish(JobState::kRejected, "coil not in the allow-list", ctx.nowMs);
  }
  const modbus::Response response = ctx.client->writeSingleCoil(address, true);
  ctx.budget->record(address, ctx.nowMs);
  if (!response.ok()) {
    return finish(JobState::kFailed, modbus::toString(response.error), ctx.nowMs);
  }
  return finish(JobState::kSucceeded, "", ctx.nowMs);
}

}  // namespace atrea::policy
