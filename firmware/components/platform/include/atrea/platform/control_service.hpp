// SPDX-License-Identifier: Apache-2.0
//
// Hands control requests (M4) from the web server to the unit tasks and keeps the audit log.
// One request per unit at a time; the unit task runs it between polls (policy::ControlJob).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "atrea/policy/control_job.hpp"
#include "atrea/webapi/api.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace atrea::platform {

/// Loads the audit log and remembers the "Allow control" setting. Call before the unit tasks
/// and the web server start.
void initControl(bool controlEnabled);

[[nodiscard]] bool controlEnabled();

/// The web server's view.
[[nodiscard]] webapi::ControlHandler& controlHandler();

// ----- for the unit tasks ------------------------------------------------------------------

void registerUnitTask(std::size_t unit, TaskHandle_t task);

struct PendingRequest {
  uint32_t id = 0;
  policy::ControlRequest request;
  std::array<char, 32> user{};
};

/// Takes the unit's queued request, if any.
bool takeRequest(std::size_t unit, PendingRequest& out);

/// Publishes the unit's job status; a finished job is added to the audit log once.
void reportJob(std::size_t unit, const policy::JobStatus& status);

}  // namespace atrea::platform
