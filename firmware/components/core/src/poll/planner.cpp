// SPDX-License-Identifier: Apache-2.0
#include "atrea/poll/planner.hpp"

#include <cstdint>

namespace atrea::poll {
namespace {

// Signed distance a - b, correct across uint32 wrap-around (about 49.7 days).
int32_t diff(uint32_t a, uint32_t b) { return static_cast<int32_t>(a - b); }

}  // namespace

PollPlanner::PollPlanner(uint32_t minSpacingMs) : spacingMs_(minSpacingMs) {}

void PollPlanner::reset(uint32_t nowMs) {
  // The spacing rule applies to the unit, not the connection: the last slot is kept, so a
  // quick reconnect cannot send a batch too early.
  expedited_.fill(false);
  for (const auto& b : allBatches()) {
    // Configuration must be known before values can be validated, so it goes first.
    const bool config = b.intervalMs >= 3600U * 1000U;
    nextDueMs_.at(index(b.id)) = config ? nowMs - 1 : nowMs;
  }
}

bool PollPlanner::slotFree(uint32_t nowMs) const {
  return !anySlotUsed_ || diff(nowMs, lastSlotMs_) >= static_cast<int32_t>(spacingMs_);
}

void PollPlanner::claim(uint32_t nowMs) {
  anySlotUsed_ = true;
  lastSlotMs_ = nowMs;
}

std::optional<BatchId> PollPlanner::next(uint32_t nowMs) {
  if (!slotFree(nowMs)) {
    return std::nullopt;
  }
  // An expedited batch (e.g. read-back after a write) goes first; otherwise the most overdue
  // batch wins, ties going to the lower index (the priority order in batches.cpp).
  std::optional<std::size_t> best;
  int32_t bestOverdue = -1;
  for (std::size_t i = 0; i < kBatchCount; ++i) {
    if (expedited_.at(i)) {
      best = i;
      break;
    }
    const int32_t overdue = diff(nowMs, nextDueMs_.at(i));
    if (overdue > bestOverdue) {
      best = i;
      bestOverdue = overdue;
    }
  }
  if (!best) {
    return std::nullopt;
  }
  const Batch& chosen = allBatches().at(*best);
  expedited_.at(*best) = false;
  // Fixed rate: count the next run from when this one was due, so waiting for a free slot
  // does not stretch the interval. If it fell a whole interval behind, restart from now.
  uint32_t& due = nextDueMs_.at(*best);
  due += chosen.intervalMs;
  if (diff(nowMs, due) >= 0) {
    due = nowMs + chosen.intervalMs;
  }
  claim(nowMs);
  return chosen.id;
}

bool PollPlanner::claimSlotForWrite(uint32_t nowMs) {
  if (!slotFree(nowMs)) {
    return false;
  }
  claim(nowMs);
  return true;
}

void PollPlanner::expedite(BatchId id, uint32_t nowMs) {
  expedited_.at(index(id)) = true;
  nextDueMs_.at(index(id)) = nowMs;
}

uint32_t PollPlanner::msUntilSlot(uint32_t nowMs) const {
  if (slotFree(nowMs)) {
    return 0;
  }
  return spacingMs_ - static_cast<uint32_t>(diff(nowMs, lastSlotMs_));
}

}  // namespace atrea::poll
