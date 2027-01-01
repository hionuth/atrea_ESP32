// SPDX-License-Identifier: Apache-2.0
//
// ATOM Lite button (GPIO39, active low, external pull-up).
#pragma once

#include <cstdint>

namespace atrea::platform {

void initButton();
[[nodiscard]] bool buttonPressed();

/// True if the button is held continuously for `holdMs` from now (checked at boot for
/// factory reset). Returns early as soon as it is released.
[[nodiscard]] bool buttonHeldFor(uint32_t holdMs);

}  // namespace atrea::platform
