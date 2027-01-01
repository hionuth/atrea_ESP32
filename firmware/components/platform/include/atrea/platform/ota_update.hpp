// SPDX-License-Identifier: Apache-2.0
//
// Firmware updates over HTTPS (ADR-0012): the upload is streamed into the other app slot, its
// header is checked first (project, version, size), and ESP-IDF verifies the signature at the
// end. A new image has to pass a self-test after booting, or the bootloader rolls it back.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

#include "esp_http_server.h"

namespace atrea::platform {

struct OtaOutcome {
  int status = 500;                // HTTP status for the reply
  std::string_view title;          // problem title (status >= 400)
  std::string_view detail;         // problem detail (status >= 400)
  std::array<char, 33> version{};  // the new firmware's version (status 200)
};

/// Receives an app image from the request body and makes it the next boot image. The caller
/// has already authorised the request and restarts the device after a 200.
OtaOutcome receiveFirmware(httpd_req_t* req, bool allowDowngrade);

/// True while an upload is being written (the LED shows purple).
[[nodiscard]] bool otaInProgress();

/// After an update the running image is on probation. Call about once a second with whether
/// the device is healthy (Wi-Fi up, web server running). Healthy for 60 s in a row marks the
/// image valid; not valid 5 minutes after boot rolls back to the previous image.
void otaSelfTestTick(bool healthy);

/// Logs whether this boot is a new image on probation (call once at start-up).
void logOtaState();

}  // namespace atrea::platform
