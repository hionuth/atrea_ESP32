// SPDX-License-Identifier: Apache-2.0
//
// M0 skeleton: boots, reports firmware and chip details, then idles.
// The chip revision matters for the Secure Boot V2 decision (open question Q6).

#include "atrea/rd5/temperature.hpp"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {
constexpr const char* kTag = "atrea";
}  // namespace

extern "C" void app_main(void) {
  const esp_app_desc_t* app = esp_app_get_description();
  ESP_LOGI(kTag, "Atrea controller %s (IDF %s)", app->version, app->idf_ver);

  esp_chip_info_t chip{};
  esp_chip_info(&chip);
  ESP_LOGI(kTag, "Chip model %d, revision v%d.%d, %d core(s)", static_cast<int>(chip.model),
           chip.revision / 100, chip.revision % 100, chip.cores);

  // Smoke-test the portable core from firmware: 0xFFCE is -5.0 degrees C.
  const auto sample = atrea::rd5::decodeTemperature(0xFFCE);
  ESP_LOGI(kTag, "Core self-check: %s", (sample && sample->tenths == -50) ? "ok" : "FAILED");

  for (;;) {
    ESP_LOGI(kTag, "Free heap: %lu bytes", static_cast<unsigned long>(esp_get_free_heap_size()));
    vTaskDelay(pdMS_TO_TICKS(60000));
  }
}
