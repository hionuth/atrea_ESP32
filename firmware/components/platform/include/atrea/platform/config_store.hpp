// SPDX-License-Identifier: Apache-2.0
//
// Device configuration: defaults from Kconfig, overridden by values stored in NVS.
// Secrets (Wi-Fi password) are never logged. See docs/07-security.md for NVS encryption.
#pragma once

#include <array>
#include <cstdint>

#include "esp_err.h"

namespace atrea::platform {

inline constexpr std::size_t kUnitCount = 2;

struct UnitConfig {
  std::array<char, 32> name{};
  std::array<char, 64> host{};  // empty = unit disabled
  uint16_t port = 502;

  [[nodiscard]] bool enabled() const { return host[0] != '\0'; }
};

struct DeviceConfig {
  std::array<char, 33> wifiSsid{};
  std::array<char, 65> wifiPassword{};
  std::array<UnitConfig, kUnitCount> units{};
  uint32_t pollSpacingMs = 5000;
  std::array<char, 48> timezone{};
  bool controlEnabled = false;  // "Allow control" (M4): off until the admin switches it on
  uint8_t scheduleMode = 0;     // 0 the units run the schedule (Mode B), 1 this controller (M6)

  [[nodiscard]] bool provisioned() const { return wifiSsid[0] != '\0'; }
};

/// Initialises NVS (erasing it only if its format is incompatible).
esp_err_t initStorage();

/// Loads the configuration: Kconfig defaults first, then any values stored in NVS.
DeviceConfig loadConfig();

/// Stores the configuration in NVS.
esp_err_t saveConfig(const DeviceConfig& config);

/// Factory reset: erases the stored configuration, accounts, TLS identity and audit log. Kconfig
/// defaults apply afterwards; a new certificate and (dev) admin are created at the next boot.
esp_err_t eraseConfig();

}  // namespace atrea::platform
