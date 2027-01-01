// SPDX-License-Identifier: Apache-2.0
//
// Slot scheduler for one unit: at most one request batch per slot, slots at least
// `minSpacingMs` apart (RD5 rule), writes take precedence over polling.
// Time is passed in as milliseconds from any monotonic clock; wrap-around safe.
#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "atrea/poll/batches.hpp"

namespace atrea::poll {

class PollPlanner {
 public:
  static constexpr uint32_t kDefaultSpacingMs = 5000;

  explicit PollPlanner(uint32_t minSpacingMs = kDefaultSpacingMs);

  /// After (re)connecting: every batch is due now, configuration first. The spacing from
  /// the last slot before the reconnect still applies.
  void reset(uint32_t nowMs);

  /// Claims the current slot for the most overdue batch, if a slot is free and a batch is due.
  [[nodiscard]] std::optional<BatchId> next(uint32_t nowMs);

  /// Claims the current slot for a write. Returns false if the spacing has not elapsed.
  [[nodiscard]] bool claimSlotForWrite(uint32_t nowMs);

  /// Makes a batch due immediately (e.g. read back after a write).
  void expedite(BatchId id, uint32_t nowMs);

  /// Milliseconds until a slot is free (0 if free now).
  [[nodiscard]] uint32_t msUntilSlot(uint32_t nowMs) const;

 private:
  [[nodiscard]] bool slotFree(uint32_t nowMs) const;
  void claim(uint32_t nowMs);

  uint32_t spacingMs_;
  bool anySlotUsed_ = false;
  uint32_t lastSlotMs_ = 0;
  std::array<uint32_t, kBatchCount> nextDueMs_{};
  std::array<bool, kBatchCount> expedited_{};
};

}  // namespace atrea::poll
