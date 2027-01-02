// SPDX-License-Identifier: Apache-2.0
#include "atrea/app/unit_monitor.hpp"

#include <algorithm>

namespace atrea::app {
namespace {

bool isTransportFailure(modbus::Error e) {
  return e == modbus::Error::kTimeout || e == modbus::Error::kDisconnected;
}

int32_t diff(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b); }

}  // namespace

UnitMonitor::UnitMonitor(ModbusClient& client, uint32_t spacingMs)
    : client_(&client), planner_(spacingMs) {}

void UnitMonitor::start(uint32_t nowMs) {
  planner_.reset(nowMs);
  needsReset_ = false;
  waitingToRetry_ = false;
}

uint32_t UnitMonitor::backoffMs(uint16_t failures) {
  if (failures == 0) {
    return 0;
  }
  const uint16_t shift = std::min<uint16_t>(static_cast<uint16_t>(failures - 1U), 6U);
  return std::min(kMaxBackoffMs, kMinBackoffMs << shift);
}

uint32_t UnitMonitor::step(uint32_t nowMs) {
  job_.expire(nowMs);
  if (waitingToRetry_ && diff(retryAtMs_, nowMs) > 0) {
    return static_cast<uint32_t>(diff(retryAtMs_, nowMs));
  }
  if (needsReset_) {
    planner_.reset(nowMs);  // after a reconnect, re-read configuration first
    needsReset_ = false;
  }
  if (!job_.wantsSlot()) {
    // A timed change whose time is up: hand the parameter back to the unit's schedule (M5).
    if (const auto resume = overrides_.due(state_, nowMs)) {
      job_.start(nextOwnJobId_++, *resume, "timer", nowMs);
    }
  }
  if (job_.wantsSlot() && planner_.claimSlotForWrite(nowMs)) {
    const bool done = job_.step(*client_, state_, budget_, controlEnabled_, nowMs);
    ++revision_;  // the job reads control values into the state
    if (done) {
      overrides_.onJobFinished(job_.status());
      planner_.expedite(poll::BatchId::kControl, nowMs);  // show the result everywhere soon
      if (job_.status().request.action == policy::Action::kResetAlarms ||
          job_.status().request.action == policy::Action::kResetFilter) {
        planner_.expedite(poll::BatchId::kAlarmsA, nowMs);
        planner_.expedite(poll::BatchId::kAlarmsB, nowMs);
      }
    }
    return std::max<uint32_t>(planner_.msUntilSlot(nowMs), 50U);
  }
  const auto id = planner_.next(nowMs);
  if (!id) {
    return std::max<uint32_t>(planner_.msUntilSlot(nowMs), 50U);
  }
  const auto& b = poll::batch(*id);
  const auto response = client_->read(b.function, b.address, b.count);
  if (model::apply(state_, *id, response, nowMs)) {
    ++revision_;
  }
  if (!response.ok() && isTransportFailure(response.error)) {
    // The transport closed the connection; retry later and start over once it is back.
    waitingToRetry_ = true;
    retryAtMs_ = nowMs + backoffMs(state_.link.consecutiveFailures);
    needsReset_ = true;
    return backoffMs(state_.link.consecutiveFailures);
  }
  waitingToRetry_ = false;
  return std::max<uint32_t>(planner_.msUntilSlot(nowMs), 50U);
}

}  // namespace atrea::app
