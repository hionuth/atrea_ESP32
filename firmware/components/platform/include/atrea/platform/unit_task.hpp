// SPDX-License-Identifier: Apache-2.0
//
// One FreeRTOS task per unit: waits for Wi-Fi, then runs app::UnitMonitor and publishes
// state changes to the state store.
#pragma once

#include <cstddef>
#include <cstdint>

#include "atrea/platform/config_store.hpp"
#include "esp_err.h"

namespace atrea::platform {

esp_err_t startUnitTask(std::size_t index, const UnitConfig& config, uint32_t spacingMs);

/// Stops polling and closes the Modbus TCP connections cleanly, waiting up to `timeoutMs` for a
/// request in progress. The units allow one connection each, so a connection dropped without
/// closing (reset) blocks reconnecting until the unit gives up on it.
void stopUnitTasks(uint32_t timeoutMs);

/// Restarts the device after stopUnitTasks. Use for every restart the firmware decides on.
[[noreturn]] void restartDevice();

}  // namespace atrea::platform
