// SPDX-License-Identifier: Apache-2.0
#include "atrea/rd5/temperature.hpp"

namespace atrea::rd5 {

std::optional<DeciCelsius> decodeTemperature(uint16_t raw) {
  const int32_t value =
      raw > 0x7FFF ? static_cast<int32_t>(raw) - 0x10000 : static_cast<int32_t>(raw);
  if (value < kMinTenths || value > kMaxTenths) {
    return std::nullopt;
  }
  return DeciCelsius{static_cast<int16_t>(value)};
}

}  // namespace atrea::rd5
