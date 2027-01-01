// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/unit_task.hpp"

#include <array>
#include <optional>

#include "atrea/app/unit_monitor.hpp"
#include "atrea/platform/state_store.hpp"
#include "atrea/platform/wifi.hpp"
#include "atrea/transport/modbus_tcp_client.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "unit";
constexpr uint32_t kStackBytes = 6144;

struct Runtime {
  Runtime(const UnitConfig& cfg, uint32_t spacingMs)
      : client(cfg.host.data(), cfg.port), monitor(client, spacingMs) {}
  std::size_t index = 0;
  transport::ModbusTcpClient client;
  app::UnitMonitor monitor;
};

std::array<std::optional<Runtime>, kUnitCount> g_runtime;

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

void run(void* arg) {
  auto& rt = *static_cast<Runtime*>(arg);
  waitForWifi(UINT32_MAX);
  rt.monitor.start(nowMs());
  uint32_t published = 0;
  bool wasOnline = false;
  for (;;) {
    const uint32_t waitMs = rt.monitor.step(nowMs());
    const auto& state = rt.monitor.state();
    if (rt.monitor.revision() != published) {
      published = rt.monitor.revision();
      publish(rt.index, published, state);
    }
    if (state.link.online != wasOnline) {
      wasOnline = state.link.online;
      if (wasOnline) {
        ESP_LOGI(kTag, "unit %u online", static_cast<unsigned>(rt.index + 1));
      } else {
        ESP_LOGW(kTag, "unit %u offline: %s", static_cast<unsigned>(rt.index + 1),
                 modbus::toString(state.link.lastError));
      }
    }
    vTaskDelay(pdMS_TO_TICKS(waitMs > 0 ? waitMs : 1));
  }
}

}  // namespace

esp_err_t startUnitTask(std::size_t index, const UnitConfig& config, uint32_t spacingMs) {
  auto& slot = g_runtime.at(index);
  slot.emplace(config, spacingMs);
  slot->index = index;
  markEnabled(index, true);
  ESP_LOGI(kTag, "unit %u: %s at %s:%u", static_cast<unsigned>(index + 1), config.name.data(),
           config.host.data(), config.port);
  const BaseType_t ok =
      xTaskCreate(run, index == 0 ? "unit1" : "unit2", kStackBytes, &*slot, 5, nullptr);
  return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

}  // namespace atrea::platform
