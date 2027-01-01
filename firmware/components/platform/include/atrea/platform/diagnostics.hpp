// SPDX-License-Identifier: Apache-2.0
//
// Diagnostics for admins (docs/03-firmware-design.md#logging-and-diagnostics): the newest log
// lines in RAM, device facts, and the core dump of the last crash.
#pragma once

#include "atrea/webapi/api.hpp"
#include "esp_http_server.h"

namespace atrea::platform {

/// Starts copying log output into the RAM ring buffer (it still goes to the serial port too).
/// Call first thing in app_main, so the boot log is captured.
void startLogCapture();

/// The diagnostics handler for the API.
[[nodiscard]] webapi::DiagnosticsHandler& diagnostics();

/// Sends the stored core dump (ELF) as the response body, or 404 if there is none. The caller
/// has already authorised the request.
esp_err_t sendCoreDump(httpd_req_t* req);

}  // namespace atrea::platform
