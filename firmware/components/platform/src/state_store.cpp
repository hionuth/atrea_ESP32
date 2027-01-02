// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/state_store.hpp"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace atrea::platform {
namespace {

SemaphoreHandle_t g_mutex = nullptr;
std::array<UnitSnapshot, kUnitCount> g_units{};

class Lock {
 public:
  Lock() { xSemaphoreTake(g_mutex, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_mutex); }
  Lock(const Lock&) = delete;
  Lock& operator=(const Lock&) = delete;
  Lock(Lock&&) = delete;
  Lock& operator=(Lock&&) = delete;
};

}  // namespace

void initStateStore() { g_mutex = xSemaphoreCreateMutex(); }

void publish(std::size_t unit, uint32_t revision, const model::UnitState& state) {
  const Lock lock;
  g_units.at(unit).revision = revision;
  g_units.at(unit).state = state;
}

void publishOverrides(std::size_t unit, const std::array<uint32_t, 2>& untilMs) {
  const Lock lock;
  g_units.at(unit).overrideUntilMs = untilMs;
}

void markEnabled(std::size_t unit, bool enabled) {
  const Lock lock;
  g_units.at(unit).enabled = enabled;
}

UnitSnapshot snapshot(std::size_t unit) {
  const Lock lock;
  return g_units.at(unit);
}

}  // namespace atrea::platform
