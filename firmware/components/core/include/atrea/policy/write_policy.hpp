// SPDX-License-Identifier: Apache-2.0
//
// The only gate between a control request and a Modbus write (ADR-0006). Pure functions and a
// small budget; the control job (control_job.hpp) asks it before every write.
#pragma once

#include <array>
#include <cstdint>
#include <optional>

#include "atrea/model/unit_state.hpp"
#include "atrea/rd5/registers.hpp"

namespace atrea::policy {

/// What a user (or, later, the scheduler) can ask a unit to do.
enum class Action : uint8_t {
  kSetPower,     // H10708
  kSetMode,      // H10709
  kSetSource,    // H10700.. for power or mode: 0 Manual, 1 Schedule
  kResetFilter,  // C10007
  kResetAlarms,  // C10005
};

/// Parameters whose control source can be changed (index into H10700..H10703).
enum class Parameter : uint8_t { kPower = 0, kMode = 1 };

struct ControlRequest {
  Action action = Action::kSetPower;
  uint16_t value = 0;                       // power, mode or source value
  Parameter parameter = Parameter::kPower;  // kSetSource only
  uint16_t durationMin = 0;  // power/mode on schedule: hand back after this long (0 = at the
                             // schedule's next step, as the unit does by itself). Mode B1, M5.
};

enum class Verdict : uint8_t {
  kAllowed,
  kNoOp,             // already in effect: nothing to write
  kControlDisabled,  // the admin hasn't enabled control
  kUnitOffline,
  kConfigUnknown,  // configuration not read yet, so ranges can't be checked
  kStale,          // control values too old to decide on
  kPowerReadOnly,  // fan control by external inputs (H10510 = 3) or unsupported method
  kPowerOutOfRange,
  kModeUnavailable,
  kSourceInvalid,
  kRateLimited,      // the same register was written less than 10 s ago
  kBudgetExhausted,  // daily write budget used up
};

[[nodiscard]] const char* toString(Verdict verdict);

/// Allowed power values for a fan-control method (docs/04 "Power values").
struct PowerRange {
  enum class Kind : uint8_t { kPercent, kLevels, kReadOnly };
  Kind kind = Kind::kReadOnly;
  uint16_t min = 0;  // smallest non-zero value (kPercent) or highest level (kLevels: max)
  uint16_t max = 0;
  bool offAllowed = true;  // 0 = off
};

[[nodiscard]] PowerRange powerRange(std::optional<rd5::FanControlMethod> method);
[[nodiscard]] bool powerAllowed(const PowerRange& range, uint16_t value);

/// Whether the unit's configuration offers a mode (docs/04 "Mode availability"). Needs the
/// configuration and, for night precooling, the season.
[[nodiscard]] bool modeAvailable(rd5::Mode mode, const model::UnitState& state);

/// The ADR-0006 allow-list: FC06 to H10700..H10703 and H10708..H10711, FC05 to C10005, C10007.
[[nodiscard]] bool registerAllowed(uint16_t address);
[[nodiscard]] bool coilAllowed(uint16_t address);

inline constexpr uint32_t kMinWriteIntervalMs = 10'000;  // per register
inline constexpr uint32_t kBudgetWindowMs = 24U * 3600U * 1000U;
inline constexpr uint16_t kDefaultDailyBudget = 500;  // writes per unit per 24 h
inline constexpr uint32_t kMaxControlAgeMs = 60'000;  // decide only on fresh values

/// Per-unit rate limit and daily budget. Counts writes actually sent.
class WriteBudget {
 public:
  explicit WriteBudget(uint16_t dailyBudget = kDefaultDailyBudget) : daily_(dailyBudget) {}
  [[nodiscard]] bool registerReady(uint16_t address, uint32_t nowMs) const;
  [[nodiscard]] bool budgetLeft(uint32_t nowMs) const;
  void record(uint16_t address, uint32_t nowMs);
  [[nodiscard]] uint16_t usedToday(uint32_t nowMs) const;

 private:
  struct Last {
    uint16_t address = 0;
    uint32_t atMs = 0;
    bool used = false;
  };
  std::array<Last, 10> last_{};  // one per allow-listed address
  uint16_t daily_;
  uint32_t windowStartMs_ = 0;
  uint16_t count_ = 0;
  bool windowStarted_ = false;
};

struct PolicyInputs {
  const model::UnitState* state = nullptr;
  uint32_t nowMs = 0;
  bool controlEnabled = false;
  const WriteBudget* budget = nullptr;  // null: rate limit and budget not checked (API pre-check)
};

/// Decides on a request against the unit's current state. The job calls it again right before
/// writing, with fresh values; the API calls it first to answer at once.
[[nodiscard]] Verdict check(const ControlRequest& request, const PolicyInputs& in);

/// The register (FC06) or coil (FC05) a request writes first.
[[nodiscard]] uint16_t targetAddress(const ControlRequest& request);

}  // namespace atrea::policy
