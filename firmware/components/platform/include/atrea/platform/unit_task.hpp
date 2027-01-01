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

}  // namespace atrea::platform
