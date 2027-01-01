// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/status_led.hpp"

#include <atomic>
#include <cmath>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "led_strip.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "led";
constexpr int kGpio = 27;
constexpr uint32_t kFrameMs = 50;
constexpr uint8_t kBrightness = 40;  // of 255: the LED is very bright at full power

std::atomic<app::Indicator> g_indicator{app::Indicator::kSetup};
led_strip_handle_t g_strip = nullptr;

struct Rgb {
  uint8_t r, g, b;
};

Rgb colour(app::Indicator indicator) {
  switch (indicator) {
    case app::Indicator::kSetup:
      return {0, 0, kBrightness};
    case app::Indicator::kOk:
      return {0, kBrightness, 0};
    case app::Indicator::kWarning:
      return {kBrightness, kBrightness / 2, 0};
    case app::Indicator::kAlarm:
      return {kBrightness, 0, 0};
    case app::Indicator::kUpdating:
      return {kBrightness / 2, 0, kBrightness};
    case app::Indicator::kConfirm:
      return {kBrightness, kBrightness, kBrightness};
  }
  return {0, 0, 0};
}

// 0..1 brightness factor for frame `tick`: breathing in setup, blinking on alarm, steady else.
float envelope(app::Indicator indicator, uint32_t tick) {
  if (indicator == app::Indicator::kSetup) {
    const float phase = static_cast<float>(tick % 60) / 60.0F;  // 3 s period
    return 0.15F + 0.85F * (0.5F - 0.5F * std::cos(phase * 2.0F * static_cast<float>(M_PI)));
  }
  if (indicator == app::Indicator::kAlarm) {
    return (tick / 10) % 2 == 0 ? 1.0F : 0.0F;  // 1 Hz blink
  }
  if (indicator == app::Indicator::kConfirm) {
    return (tick / 3) % 2 == 0 ? 1.0F : 0.0F;  // fast blink: "press the button"
  }
  return 1.0F;
}

void task(void* /*arg*/) {
  for (uint32_t tick = 0;; ++tick) {
    const auto indicator = g_indicator.load();
    const Rgb c = colour(indicator);
    const float k = envelope(indicator, tick);
    led_strip_set_pixel(g_strip, 0, static_cast<uint32_t>(static_cast<float>(c.r) * k),
                        static_cast<uint32_t>(static_cast<float>(c.g) * k),
                        static_cast<uint32_t>(static_cast<float>(c.b) * k));
    led_strip_refresh(g_strip);
    vTaskDelay(pdMS_TO_TICKS(kFrameMs));
  }
}

}  // namespace

esp_err_t startStatusLed() {
  led_strip_config_t strip{};
  strip.strip_gpio_num = kGpio;
  strip.max_leds = 1;
  strip.led_model = LED_MODEL_SK6812;
  strip.color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB;
  led_strip_rmt_config_t rmt{};
  rmt.clk_src = RMT_CLK_SRC_DEFAULT;
  rmt.resolution_hz = 10 * 1000 * 1000;
  const esp_err_t err = led_strip_new_rmt_device(&strip, &rmt, &g_strip);
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "LED init failed: %s", esp_err_to_name(err));
    return err;
  }
  xTaskCreate(task, "led", 2048, nullptr, 2, nullptr);
  return ESP_OK;
}

void setIndicator(app::Indicator indicator) { g_indicator.store(indicator); }

}  // namespace atrea::platform
