// SPDX-License-Identifier: Apache-2.0
//
// Runs a unit's Mode A programme (docs/05-scheduling.md#run-loop, M6). Called about once a second
// from the unit task; it never writes itself, it returns requests for the control job, which
// applies WritePolicy (ADR-0006) as for any other change.
//
//   - A new switch point: take control (sources to Manual) where needed, then power and mode.
//   - A change from elsewhere (the unit's panel or web page) is left alone until the next switch
//     point; so is a change from this controller's app, unless it has a duration, after which
//     the current switch point applies again.
//   - Nothing happens without a synced clock, a known season or a reachable unit. After a restart
//     the current switch point applies again (writes that change nothing are skipped).
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

#include "atrea/policy/control_job.hpp"
#include "atrea/schedule/program.hpp"

namespace atrea::schedule {

inline constexpr std::string_view kSchedulerUser = "schedule";
inline constexpr uint32_t kRetryAfterMs = 60'000;

class UnitScheduler {
 public:
  struct Inputs {
    const ScheduleConfig* config = nullptr;
    std::size_t unit = 0;
    bool controllerMode = false;  // schedule_mode = controller
    bool clockSynced = false;
    LocalTime now;
    const model::UnitState* state = nullptr;
    uint32_t nowMs = 0;
    bool jobIdle = false;  // no job running or waiting on this unit
  };

  /// The next request to run, if any (only when `jobIdle`).
  [[nodiscard]] std::optional<policy::ControlRequest> tick(const Inputs& in);

  /// Every finished job on this unit: the scheduler's own (user "schedule") record what was
  /// applied; an admin's power or mode change counts as an override, until the next switch point
  /// or, with a duration, until it ends.
  void onJobFinished(const policy::JobStatus& job);

  enum class Override : uint8_t { kNone, kExternal, kApp };
  struct Status {
    bool running = false;      // the controller runs this unit's programme now
    const char* waiting = "";  // why not, when it should ("clock not synced", ...)
    std::optional<rd5::Season> season;
    std::optional<ActivePoint> active;
    std::optional<ActivePoint> next;
    Override override = Override::kNone;
    uint32_t overrideRemainingS = 0;  // app override with a duration
  };
  [[nodiscard]] Status status(const Inputs& in) const;

  /// The programme or the season settings changed: apply the current switch point again.
  void configChanged() { reset(); }

 private:
  void queue(const policy::ControlRequest& r);
  void reset();
  // tick() in parts: the point in force (nullopt: nothing to do now), starting a point, noticing
  // a change made elsewhere.
  [[nodiscard]] static std::optional<ActivePoint> pointInForce(const Inputs& in);
  void startPoint(const ActivePoint& active, const model::UnitState& state);
  void noticeExternalChange(const model::UnitState& state);

  std::array<policy::ControlRequest, 4> queue_{};
  std::size_t queued_ = 0;
  std::optional<int64_t> appliedKey_;  // startMinute of the switch point last applied
  std::optional<uint16_t> writtenPower_;
  std::optional<uint16_t> writtenMode_;
  bool applying_ = false;  // own jobs queued or running for the current point
  Override override_ = Override::kNone;
  std::optional<uint32_t> overrideUntilMs_;
  std::optional<uint32_t> retryAtMs_;
  uint32_t lastNowMs_ = 0;
};

}  // namespace atrea::schedule
