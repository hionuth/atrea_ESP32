// SPDX-License-Identifier: Apache-2.0
//
// ATOM Lite SK6812 RGB LED (GPIO27) showing the aggregate health indicator.
#pragma once

#include "atrea/app/health.hpp"
#include "esp_err.h"

namespace atrea::platform {

esp_err_t startStatusLed();
void setIndicator(app::Indicator indicator);

}  // namespace atrea::platform
