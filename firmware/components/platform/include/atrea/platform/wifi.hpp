// SPDX-License-Identifier: Apache-2.0
//
// Wi-Fi station with automatic reconnect (exponential backoff, 1 s to 60 s).
#pragma once

#include <cstdint>

#include "esp_err.h"

namespace atrea::platform {

esp_err_t startWifi(const char* ssid, const char* password);

/// Blocks until connected (got an IP) or the timeout expires. Returns true if connected.
bool waitForWifi(uint32_t timeoutMs);

[[nodiscard]] bool wifiConnected();

/// Signal strength of the current access point (dBm), or 0 when not connected.
[[nodiscard]] int8_t wifiRssi();

}  // namespace atrea::platform
