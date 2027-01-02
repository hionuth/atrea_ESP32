// SPDX-License-Identifier: Apache-2.0
//
// Wi-Fi: normal station mode with automatic reconnect (1 s to 60 s backoff), or the setup access
// point (with an idle station used only for scanning).
#pragma once

#include <cstddef>
#include <cstdint>

#include "atrea/webapi/api.hpp"
#include "esp_err.h"

namespace atrea::platform {

/// Initialises netif, the event loop and the Wi-Fi driver (once, before any start* call).
esp_err_t initNetwork();

esp_err_t startStation(const char* ssid, const char* password);

/// Starts the open setup access point (192.168.4.1). `ssidOut` receives its name. Submissions
/// made through it only take effect after the button on the device is pressed.
esp_err_t startSetupAccessPoint(char* ssidOut, std::size_t ssidSize);

/// Wi-Fi fallback: opens the same open setup access point next to the station, which keeps
/// retrying the home network. `ssidOut` receives its name.
esp_err_t openFallbackAccessPoint(char* ssidOut, std::size_t ssidSize);

/// Closes the fallback access point (back to station only).
esp_err_t closeFallbackAccessPoint();

/// Blocking scan (about 2-3 s); strongest first, hidden networks skipped, duplicates merged.
std::size_t scanNetworks(webapi::WifiNetwork* out, std::size_t max);

/// Blocks until connected (got an IP) or the timeout expires. Returns true if connected.
bool waitForWifi(uint32_t timeoutMs);

[[nodiscard]] bool wifiConnected();

/// Signal strength of the current access point (dBm), or 0 when not connected.
[[nodiscard]] int8_t wifiRssi();

/// The station's IPv4 address in host byte order (10.0.0.2 = 0x0A000002); 0 before the first
/// connection. For the certificate request (the local CA puts it in the certificate).
[[nodiscard]] uint32_t wifiIpv4();

}  // namespace atrea::platform
