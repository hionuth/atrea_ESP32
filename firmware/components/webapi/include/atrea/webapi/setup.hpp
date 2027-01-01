// SPDX-License-Identifier: Apache-2.0
//
// First-time setup request: parsing and validation (docs/06-web-api-and-ui.md#first-time-setup).
// Only reachable while the device has no Wi-Fi configuration or no account.
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace atrea::webapi {

inline constexpr std::size_t kSetupUnitCount = 2;

struct SetupUnit {
  std::array<char, 64> host{};  // empty = unit not used
  uint16_t port = 502;
};

struct SetupConfig {
  std::array<char, 33> wifiSsid{};
  std::array<char, 65> wifiPassword{};
  std::array<char, 32> adminUsername{};
  std::array<char, 65> adminPassword{};
  std::array<SetupUnit, kSetupUnitCount> units{};
  bool keepAccounts = false;  // admin fields left empty on a device that already has accounts
};

/// Saved settings shown on the Wi-Fi fallback form, so only what's wrong needs retyping. Never
/// carries a password or the admin user name: the setup network is open.
struct SetupSaved {
  std::array<char, 33> wifiSsid{};
  std::array<SetupUnit, kSetupUnitCount> units{};
};

enum class SetupProblem : uint8_t {
  kNone,
  kBadJson,
  kWifiSsid,
  kWifiPassword,
  kAdminUsername,
  kAdminPassword,
  kUnitHost,
  kUnitPort,
  kNoUnit,
};

struct SetupParse {
  SetupProblem problem = SetupProblem::kNone;
  const char* detail = "";  // human-readable reason, for the UI
  SetupConfig config;
  [[nodiscard]] bool ok() const { return problem == SetupProblem::kNone; }
};

/// Parses and validates {"wifi":{"ssid","password"},"admin":{"username","password"},
/// "units":[{"host","port"},{"host","port"}]}. When `accountsExist` (Wi-Fi fallback on a device
/// that was set up before), empty admin fields keep the existing accounts.
[[nodiscard]] SetupParse parseSetup(std::string_view json, bool accountsExist = false);

/// Parses {"units":[{"host","port"},{"host","port"}]} (settings page) into `config.units`, with
/// the same rules as setup: at least one unit, valid addresses and ports.
[[nodiscard]] SetupParse parseUnitSettings(std::string_view json);

/// Physical confirmation of a setup submission (the setup network is open, so a submission only
/// takes effect after the button on the device is pressed within the window). While one
/// submission waits, others are refused, so nobody can swap in their own just before the press.
class SetupConfirmation {
 public:
  static constexpr uint32_t kWindowS = 60;
  enum class State : uint8_t { kIdle, kWaiting, kConfirmed, kExpired };

  struct Status {
    State state = State::kIdle;
    uint32_t remainingS = 0;
    std::array<char, 33> ssid{};  // network of the pending submission
  };

  /// Accepts a validated submission. Returns false (busy) while another one is waiting or after
  /// confirmation; `remainingS` then tells how long the current one still waits.
  bool submit(const SetupConfig& config, uint32_t nowS, uint32_t& remainingS);

  /// Button pressed: returns the pending configuration if it is still within the window.
  [[nodiscard]] std::optional<SetupConfig> confirm(uint32_t nowS);

  [[nodiscard]] Status status(uint32_t nowS) const;

 private:
  [[nodiscard]] bool waiting(uint32_t nowS) const;
  SetupConfig pending_{};
  bool hasPending_ = false;
  bool confirmed_ = false;
  uint32_t submittedS_ = 0;
};

[[nodiscard]] const char* toString(SetupConfirmation::State state);

/// POSIX TZ string as the C library takes it ("EET-2EEST,M3.5.0/3,M10.5.0/4"): 1-47 printable
/// characters from the TZ alphabet (letters, digits, + - , . / : < >), starting with a letter or
/// '<'.
[[nodiscard]] bool validTimezone(std::string_view tz);

/// IPv4 dotted quad, or a host name (letters, digits, '-', '.'; labels of 1-63 characters).
[[nodiscard]] bool validHost(std::string_view host);

}  // namespace atrea::webapi
