// SPDX-License-Identifier: Apache-2.0
//
// Firmware update checks that don't need the ESP32 (docs/07-security.md#firmware-integrity).
// The signature itself is verified by ESP-IDF when the upload completes (ADR-0012); these checks
// refuse the wrong file early, before anything is written to flash.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace atrea::webapi {

/// Bytes of an app image needed to read its description: image header (24), first segment
/// header (8) and esp_app_desc_t up to the project name.
inline constexpr std::size_t kImageHeaderBytes = 112;

struct ImageInfo {
  std::array<char, 33> version{};
  std::array<char, 33> projectName{};
};

/// Reads version and project name from the start of an ESP32 app image (`data` must hold at
/// least kImageHeaderBytes). nullopt if it isn't an app image.
[[nodiscard]] std::optional<ImageInfo> readImageInfo(const uint8_t* data, std::size_t size);

/// Compares "MAJOR.MINOR.PATCH[-pre]" versions: negative, 0 or positive like strcmp. A
/// pre-release sorts before its release (0.2.0-rc1 < 0.2.0). nullopt if either isn't a version.
[[nodiscard]] std::optional<int> compareVersions(std::string_view a, std::string_view b);

enum class OtaProblem : uint8_t {
  kNone,
  kNotAnImage,    // not an ESP32 app image
  kWrongProject,  // built for another project
  kBadVersion,    // version isn't MAJOR.MINOR.PATCH
  kDowngrade,     // older than the running firmware (and downgrade not allowed)
  kTooLarge,      // doesn't fit the update partition
};

struct OtaPolicy {
  std::string_view projectName;     // the running firmware's
  std::string_view currentVersion;  // the running firmware's
  std::size_t maxImageSize = 0;     // size of the update partition
  bool allowDowngrade = false;      // admin ticked "allow an older version"
};

/// Checks an upload before it is written: `header` is its first kImageHeaderBytes and
/// `declaredSize` its Content-Length. Reinstalling the same version is allowed.
[[nodiscard]] OtaProblem checkImage(const uint8_t* header, std::size_t headerSize,
                                    std::size_t declaredSize, const OtaPolicy& policy,
                                    ImageInfo* info = nullptr);

[[nodiscard]] const char* toString(OtaProblem problem);

}  // namespace atrea::webapi
