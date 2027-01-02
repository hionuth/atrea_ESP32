// SPDX-License-Identifier: Apache-2.0
//
// Start-up and the status loop. Monitoring only in this release: the firmware contains no
// Modbus write path (ADR-0006, delivery plan M2; CI checks the linked image).

#include <array>

#include "atrea/app/health.hpp"
#include "atrea/platform/button.hpp"
#include "atrea/platform/config_store.hpp"
#include "atrea/platform/control_service.hpp"
#include "atrea/platform/diagnostics.hpp"
#include "atrea/platform/ota_update.hpp"
#include "atrea/platform/schedule_service.hpp"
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
#include "esp_timer.h"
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

// First-time setup (no Wi-Fi configuration or no account): open access point + setup page. A
// submission only takes effect when the button is pressed within 60 s (ADR-0011).
[[noreturn]] void runSetupMode() {
  std::array<char, 33> ssid{};
  ESP_ERROR_CHECK(platform::startSetupAccessPoint(ssid.data(), ssid.size()));
  ESP_ERROR_CHECK(platform::startWebServer(true));
  bool wasPressed = platform::buttonPressed();
  for (uint32_t tick = 0;; ++tick) {
    const bool awaiting = platform::setupAwaitingButton();
    platform::setIndicator(awaiting ? app::Indicator::kConfirm : app::Indicator::kSetup);
    const bool pressed = platform::buttonPressed();
    if (pressed && !wasPressed) {
      if (platform::confirmSetupByButton()) {
        ESP_LOGI(kTag, "button pressed: setup confirmed");
      } else {
        ESP_LOGI(kTag, "button pressed, but no setup is waiting for confirmation");
      }
    }
    wasPressed = pressed;
    if (tick % 600 == 0) {  // every 30 s
      ESP_LOGW(kTag, "SETUP MODE: join the Wi-Fi \"%s\" (open) and open https://192.168.4.1/",
               ssid.data());
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

// Normal operation: LED and status log every second; the button and the Wi-Fi fallback every
// 50 ms. If the home Wi-Fi has never connected 3 minutes after boot (for example a mistyped
// password in setup), the setup network opens next to the retrying station and closes again as
// soon as the home Wi-Fi connects (ADR-0011).
[[noreturn]] void runNormalLoop() {
  constexpr int64_t kFallbackAfterUs = 180LL * 1000 * 1000;
  std::array<platform::UnitSnapshot, platform::kUnitCount> units{};
  std::array<char, 33> fallbackSsid{};
  bool everConnected = false;
  bool fallbackOpen = false;
  bool wasPressed = platform::buttonPressed();
  for (uint32_t tick = 0;; ++tick) {
    const bool connected = platform::wifiConnected();
    everConnected = everConnected || connected;
    if (!everConnected && !fallbackOpen && esp_timer_get_time() >= kFallbackAfterUs &&
        platform::openFallbackAccessPoint(fallbackSsid.data(), fallbackSsid.size()) == ESP_OK) {
      platform::openSetupFallback();
      fallbackOpen = true;
      ESP_LOGW(kTag,
               "home Wi-Fi not joined after 3 min: setup network \"%s\" (open) is available "
               "at https://192.168.4.1/ while retrying",
               fallbackSsid.data());
    }
    if (fallbackOpen && connected) {
      platform::closeSetupFallback();
      platform::closeFallbackAccessPoint();
      fallbackOpen = false;
      ESP_LOGI(kTag, "home Wi-Fi connected: setup network closed");
    }
    const bool pressed = platform::buttonPressed();
    if (fallbackOpen && pressed && !wasPressed && platform::confirmSetupByButton()) {
      ESP_LOGI(kTag, "button pressed: setup confirmed");
    }
    wasPressed = pressed;

    if (fallbackOpen) {
      platform::setIndicator(platform::setupAwaitingButton() ? app::Indicator::kConfirm
                                                             : app::Indicator::kSetup);
    } else if (tick % 20 == 0) {  // once a second
      std::array<const model::UnitState*, platform::kUnitCount> enabled{};
      std::size_t count = 0;
      for (std::size_t i = 0; i < platform::kUnitCount; ++i) {
        units[i] = platform::snapshot(i);
        if (units[i].enabled) {
          enabled[count++] = &units[i].state;
        }
      }
      platform::setIndicator(
          app::aggregate({true, platform::otaInProgress(), enabled.data(), count}));
      platform::otaSelfTestTick(connected && platform::webServerRunning());
    }
    if (tick % (20 * kStatusLogEveryS) == 0) {
      for (std::size_t i = 0; i < platform::kUnitCount; ++i) {
        units[i] = platform::snapshot(i);
        if (units[i].enabled) {
          logUnit(i, units[i]);
        }
      }
      ESP_LOGI(kTag, "wifi %s rssi %d, time %s, heap free %lu min %lu", connected ? "up" : "down",
               platform::wifiRssi(), platform::timeSynced() ? "synced" : "not synced",
               static_cast<unsigned long>(esp_get_free_heap_size()),
               static_cast<unsigned long>(esp_get_minimum_free_heap_size()));
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

}  // namespace

extern "C" void app_main(void) {
  platform::startLogCapture();  // first, so the diagnostics page shows the boot log
  logBanner();
  ESP_ERROR_CHECK(platform::initStorage());
  platform::initStateStore();
  platform::startStatusLed();
  checkFactoryReset();

  const platform::DeviceConfig config = platform::loadConfig();
  ESP_ERROR_CHECK(platform::initNetwork());
  platform::initControl(config.controlEnabled);  // before the unit tasks and the web server
  platform::initSchedule(config.controlEnabled && config.scheduleMode == 1);
  ESP_ERROR_CHECK(platform::initWebServer(config));

  if (!config.provisioned() || !platform::webHasAccounts()) {
    runSetupMode();  // never returns: the device restarts after setup
  }

  ESP_ERROR_CHECK(platform::startStation(config.wifiSsid.data(), config.wifiPassword.data()));
  platform::startTimeSync(config.timezone.data());
  for (std::size_t i = 0; i < platform::kUnitCount; ++i) {
    if (config.units[i].enabled()) {
      ESP_ERROR_CHECK(platform::startUnitTask(i, config.units[i], config.pollSpacingMs));
    }
  }
  platform::logOtaState();
  if (platform::startWebServer(false) != ESP_OK) {
    ESP_LOGE(kTag, "web server failed to start; monitoring continues without it");
  }

  runNormalLoop();
}
