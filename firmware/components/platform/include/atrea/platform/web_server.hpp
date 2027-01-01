// SPDX-License-Identifier: Apache-2.0
//
// HTTPS server (REST API + WebSocket + static UI), HTTP-to-HTTPS redirect, and mDNS
// (atrea.local). All request handling runs in the server task; see docs/06-web-api-and-ui.md.
#pragma once

#include "atrea/platform/config_store.hpp"
#include "esp_err.h"

namespace atrea::platform {

esp_err_t startWebServer(const DeviceConfig& config);

}  // namespace atrea::platform
