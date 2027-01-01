// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/button.hpp"

#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace atrea::platform {
namespace {
constexpr gpio_num_t kGpio = GPIO_NUM_39;  // input-only pin, no internal pull resistors
}

void initButton() {
  gpio_config_t io{};
  io.pin_bit_mask = 1ULL << kGpio;
  io.mode = GPIO_MODE_INPUT;
  io.pull_up_en = GPIO_PULLUP_DISABLE;
  io.pull_down_en = GPIO_PULLDOWN_DISABLE;
  io.intr_type = GPIO_INTR_DISABLE;
  gpio_config(&io);
}

bool buttonPressed() { return gpio_get_level(kGpio) == 0; }

bool buttonHeldFor(uint32_t holdMs) {
  constexpr uint32_t kStepMs = 50;
  for (uint32_t held = 0; held < holdMs; held += kStepMs) {
    if (!buttonPressed()) {
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(kStepMs));
  }
  return true;
}

}  // namespace atrea::platform
