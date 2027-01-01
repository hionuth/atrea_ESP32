// SPDX-License-Identifier: Apache-2.0
//
// HTTPS server (REST API + WebSocket + static UI), HTTP-to-HTTPS redirect, and mDNS
// (atrea.local). All request handling runs in the server task; see docs/06-web-api-and-ui.md.
#pragma once

#include "atrea/platform/config_store.hpp"
#include "esp_err.h"

namespace atrea::platform {

/// Loads accounts and the TLS identity (generated at first boot). Call before deciding the mode.
esp_err_t initWebServer(const DeviceConfig& config);

/// True if at least one account exists (otherwise the device needs first-time setup).
[[nodiscard]] bool webHasAccounts();

/// Starts HTTPS (and the HTTP redirect). In setup mode only the setup API is available and mDNS
/// is not started.
esp_err_t startWebServer(bool setupMode);

/// True once the HTTPS server is running (part of the firmware self-test after an update).
[[nodiscard]] bool webServerRunning();

/// Wi-Fi fallback: switches the API into setup mode (admin fields optional) or back.
void openSetupFallback();
void closeSetupFallback();

/// Setup mode: true while a submission waits for the button.
[[nodiscard]] bool setupAwaitingButton();

/// Setup mode: the button was pressed. Applies a pending submission (then restarts) and returns
/// true, or returns false if nothing was waiting.
bool confirmSetupByButton();

}  // namespace atrea::platform
