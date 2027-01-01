// SPDX-License-Identifier: Apache-2.0
//
// Start-up and the status loop. Monitoring only in this release: the firmware contains no
// Modbus write path (ADR-0006, delivery plan M2; CI checks the linked image).

#include <array>

#include "atrea/app/health.hpp"
#include "atrea/platform/button.hpp"
#include "atrea/platform/config_store.hpp"
#include "atrea/platform/state_store.hpp"
#include "atrea/platform/status_led.hpp"
#include "atrea/platform/time_sync.hpp"
#include "atrea/platform/unit_task.hpp"
#include "atrea/platform/web_server.hpp"
#include "atrea/platform/wifi.hpp"
#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

using namespace atrea;  // NOLINT(google-build-using-namespace)

constexpr const char* kTag = "atrea";
constexpr uint32_t kFactoryResetHoldMs = 10000;
constexpr uint32_t kStatusLogEveryS = 60;

void logBanner() {
  const esp_app_desc_t* app = esp_app_get_description();
  esp_chip_info_t chip{};
  esp_chip_info(&chip);
  ESP_LOGI(kTag, "Atrea controller %s (IDF %s), chip revision v%d.%d", app->version, app->idf_ver,
           chip.revision / 100, chip.revision % 100);
}

void checkFactoryReset() {
  platform::initButton();
  if (!platform::buttonPressed()) {
    return;
  }
  ESP_LOGW(kTag, "button held at boot: keep holding for 10 s to erase the configuration");
  if (platform::buttonHeldFor(kFactoryResetHoldMs)) {
    ESP_ERROR_CHECK(platform::eraseConfig());
    ESP_LOGW(kTag, "configuration erased, restarting");
    esp_restart();
  }
}

void logUnit(std::size_t i, const platform::UnitSnapshot& u) {
  const auto& s = u.state;
  if (!s.link.online) {
    if (s.link.lastError == modbus::Error::kNone) {
      ESP_LOGI(kTag, "unit %u: connecting", static_cast<unsigned>(i + 1));
    } else {
      ESP_LOGW(kTag, "unit %u: offline (%s)", static_cast<unsigned>(i + 1),
               modbus::toString(s.link.lastError));
    }
    return;
  }
  auto temp = [&s](model::Sensor sensor) {
    const auto t = s.temperature(sensor);
    return t ? static_cast<double>(t->celsius()) : 0.0;
  };
  ESP_LOGI(kTag, "unit %u: %s, power %u, source %s, ODA %.1f SUP %.1f IDA %.1f, alarms %u",
           static_cast<unsigned>(i + 1), rd5::toString(s.control.mode), s.control.power,
           rd5::toString(s.control.sources[0]), temp(model::Sensor::kOutdoor),
           temp(model::Sensor::kSupply), temp(model::Sensor::kIndoor),
           static_cast<unsigned>(s.alarms.count()));
}

}  // namespace

extern "C" void app_main(void) {
  logBanner();
  ESP_ERROR_CHECK(platform::initStorage());
  platform::initStateStore();
  platform::startStatusLed();
  checkFactoryReset();

  const platform::DeviceConfig config = platform::loadConfig();
  if (!config.provisioned()) {
    platform::setIndicator(app::Indicator::kSetup);
    ESP_LOGW(kTag,
             "not provisioned: no Wi-Fi configured (setup access point arrives later in M2;"
             " for development set CONFIG_ATREA_WIFI_SSID in sdkconfig.local)");
    for (;;) {
      vTaskDelay(pdMS_TO_TICKS(60000));
    }
  }

  ESP_ERROR_CHECK(platform::startWifi(config.wifiSsid.data(), config.wifiPassword.data()));
  platform::startTimeSync(config.timezone.data());
  for (std::size_t i = 0; i < platform::kUnitCount; ++i) {
    if (config.units[i].enabled()) {
      ESP_ERROR_CHECK(platform::startUnitTask(i, config.units[i], config.pollSpacingMs));
    }
  }

  if (platform::startWebServer(config) != ESP_OK) {
    ESP_LOGE(kTag, "web server failed to start; monitoring continues without it");
  }

  std::array<platform::UnitSnapshot, platform::kUnitCount> units{};
  for (uint32_t seconds = 0;; ++seconds) {
    std::array<const model::UnitState*, platform::kUnitCount> enabled{};
    std::size_t count = 0;
    for (std::size_t i = 0; i < platform::kUnitCount; ++i) {
      units[i] = platform::snapshot(i);
      if (units[i].enabled) {
        enabled[count++] = &units[i].state;
      }
    }
    platform::setIndicator(app::aggregate({true, false, enabled.data(), count}));
    if (seconds % kStatusLogEveryS == 0) {
      for (std::size_t i = 0; i < platform::kUnitCount; ++i) {
        if (units[i].enabled) {
          logUnit(i, units[i]);
        }
      }
      ESP_LOGI(kTag, "wifi %s rssi %d, time %s, heap free %lu min %lu",
               platform::wifiConnected() ? "up" : "down", platform::wifiRssi(),
               platform::timeSynced() ? "synced" : "not synced",
               static_cast<unsigned long>(esp_get_free_heap_size()),
               static_cast<unsigned long>(esp_get_minimum_free_heap_size()));
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
}
