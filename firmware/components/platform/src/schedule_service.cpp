// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/schedule_service.hpp"

#include <array>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "nvs.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "schedule";
constexpr const char* kNamespace = "sched";

SemaphoreHandle_t g_mutex = nullptr;
schedule::ScheduleConfig g_config;
uint32_t g_version = 1;
bool g_controllerMode = false;
uint8_t g_handBack = 0;  // bit per unit
std::array<schedule::UnitScheduler::Status, schedule::kUnitCount> g_status{};

class Lock {
 public:
  Lock() { xSemaphoreTake(g_mutex, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_mutex); }
  Lock(const Lock&) = delete;
  Lock& operator=(const Lock&) = delete;
  Lock(Lock&&) = delete;
  Lock& operator=(Lock&&) = delete;
};

// Both called with the mutex held.
bool store(const schedule::ScheduleConfig& c) {
  static std::array<uint8_t, schedule::ScheduleConfig::kSerializedMax> blob{};
  const std::size_t n = c.serialize(blob.data(), blob.size());
  nvs_handle_t h = 0;
  if (n == 0 || nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) {
    return false;
  }
  const bool ok = nvs_set_blob(h, "config", blob.data(), n) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  return ok;
}

void storeHandBack() {
  nvs_handle_t h = 0;
  if (nvs_open(kNamespace, NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, "handback", g_handBack);
    nvs_commit(h);
    nvs_close(h);
  }
}

class PlatformSchedule final : public webapi::ScheduleHandler {
 public:
  schedule::ScheduleConfig config() override {
    const Lock lock;
    return g_config;
  }
  bool save(const schedule::ScheduleConfig& next) override {
    const Lock lock;
    if (!store(next)) {
      return false;
    }
    if (g_controllerMode) {
      // A unit whose programme is switched off goes back to its own schedule.
      for (std::size_t u = 0; u < schedule::kUnitCount; ++u) {
        if (g_config.units.at(u).enabled && !next.units.at(u).enabled) {
          g_handBack = static_cast<uint8_t>(g_handBack | (1U << u));
        }
        if (next.units.at(u).enabled) {
          g_handBack = static_cast<uint8_t>(g_handBack & ~(1U << u));
        }
      }
      storeHandBack();
    }
    g_config = next;
    ++g_version;
    ESP_LOGI(kTag, "programmes saved");
    return true;
  }
  schedule::UnitScheduler::Status status(std::size_t unit) override {
    const Lock lock;
    return g_status.at(unit);
  }
};

PlatformSchedule g_handler;

}  // namespace

void initSchedule(bool controller) {
  g_mutex = xSemaphoreCreateMutex();
  g_controllerMode = controller;
  nvs_handle_t h = 0;
  if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
    static std::array<uint8_t, schedule::ScheduleConfig::kSerializedMax> blob{};
    std::size_t size = blob.size();
    if (nvs_get_blob(h, "config", blob.data(), &size) == ESP_OK &&
        !g_config.deserialize(blob.data(), size)) {
      ESP_LOGW(kTag, "stored programmes unreadable; starting empty");
    }
    nvs_get_u8(h, "handback", &g_handBack);
    nvs_close(h);
  }
  ESP_LOGI(kTag, "%s runs the schedule%s", controller ? "this controller" : "the units",
           g_handBack != 0 ? "; handing control back to the units" : "");
}

bool controllerMode() { return g_controllerMode; }

webapi::ScheduleHandler& scheduleHandler() { return g_handler; }

bool controllerRunsUnit(std::size_t unit) {
  const Lock lock;
  return g_controllerMode && g_config.units.at(unit).enabled;
}

void scheduleModeChanging(bool fromController, bool toController) {
  if (!fromController || toController) {
    return;
  }
  const Lock lock;
  for (std::size_t u = 0; u < schedule::kUnitCount; ++u) {
    if (g_config.units.at(u).enabled) {
      g_handBack = static_cast<uint8_t>(g_handBack | (1U << u));
    }
  }
  storeHandBack();
}

uint32_t scheduleVersion() {
  const Lock lock;
  return g_version;
}

void copySchedule(schedule::ScheduleConfig& out) {
  const Lock lock;
  out = g_config;
}

void publishScheduleStatus(std::size_t unit, const schedule::UnitScheduler::Status& status) {
  const Lock lock;
  g_status.at(unit) = status;
}

bool handBackPending(std::size_t unit) {
  const Lock lock;
  const bool runByController = g_controllerMode && g_config.units.at(unit).enabled;
  return !runByController && (g_handBack & (1U << unit)) != 0;
}

void handBackDone(std::size_t unit) {
  const Lock lock;
  g_handBack = static_cast<uint8_t>(g_handBack & ~(1U << unit));
  storeHandBack();
  ESP_LOGI(kTag, "unit %u: control handed back to its own schedule",
           static_cast<unsigned>(unit + 1));
}

}  // namespace atrea::platform
