// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <optional>

namespace atrea::rd5 {

/// A temperature in tenths of a degree Celsius, exactly as RD5 reports it.
struct DeciCelsius {
  int16_t tenths;

  [[nodiscard]] constexpr float celsius() const { return static_cast<float>(tenths) / 10.0F; }
  friend constexpr bool operator==(DeciCelsius a, DeciCelsius b) { return a.tenths == b.tenths; }
};

/// Lowest and highest temperatures RD5 documents for its sensor registers:
/// 65036..65535 encode -50.0..-0.1 degrees C, 0..1300 encode 0.0..130.0 degrees C.
inline constexpr int16_t kMinTenths = -500;
inline constexpr int16_t kMaxTenths = 1300;

/// Decodes a raw RD5 temperature register (16-bit two's complement, x0.1 degrees C).
/// Returns std::nullopt for values outside the documented range.
/// "Sensor not connected" sentinels are not handled yet (open question Q7).
[[nodiscard]] std::optional<DeciCelsius> decodeTemperature(uint16_t raw);

}  // namespace atrea::rd5
