// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/unit_task.hpp"

#include <array>
#include <atomic>
#include <ctime>
#include <optional>

#include "atrea/app/unit_monitor.hpp"
#include "atrea/platform/control_service.hpp"
#include "atrea/platform/schedule_service.hpp"
#include "atrea/platform/state_store.hpp"
#include "atrea/platform/time_sync.hpp"
#include "atrea/platform/wifi.hpp"
#include "atrea/transport/modbus_tcp_client.hpp"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "unit";
constexpr uint32_t kStackBytes = 6144;
constexpr uint32_t kScheduleJobIds = 0xC000'0000U;  // the monitor's own timers use 0x8000'0000+
constexpr uint32_t kHandBackJobIds = 0xE000'0000U;
constexpr char kHandBackUser[] = "hand-back";  // NOLINT(cppcoreguidelines-avoid-c-arrays)

// Local wall-clock time (the time zone from the settings), for the Mode A programmes.
schedule::LocalTime localNow() {
  const std::time_t t = std::time(nullptr);
  std::tm l{};
  localtime_r(&t, &l);
  schedule::LocalTime now;
  now.clock = {static_cast<uint16_t>(l.tm_year + 1900), static_cast<uint8_t>(l.tm_mon + 1),
               static_cast<uint8_t>(l.tm_mday),         static_cast<uint8_t>(l.tm_hour),
               static_cast<uint8_t>(l.tm_min),          static_cast<uint8_t>(l.tm_sec)};
  now.weekday = static_cast<uint8_t>((l.tm_wday + 6) % 7);  // tm: 0 = Sunday; ours: 0 = Monday
  return now;
}

struct Runtime {
  Runtime(const UnitConfig& cfg, uint32_t spacingMs)
      : client(cfg.host.data(), cfg.port), monitor(client, spacingMs) {}
  std::size_t index = 0;
  transport::ModbusTcpClient client;
  app::UnitMonitor monitor;
  TaskHandle_t task = nullptr;
  std::atomic<bool> stop{false};
  std::atomic<bool> stopped{false};
  // Mode A (M6)
  schedule::UnitScheduler scheduler;
  schedule::ScheduleConfig schedule;  // this task's copy of the programmes
  uint32_t scheduleVersion = 0;
  uint32_t nextScheduleJob = kScheduleJobIds;
  uint32_t handBackJob = 0;  // the hand-back job in progress
  uint32_t nextHandBackJob = kHandBackJobIds;
  uint32_t handBackRetryMs = 0;
  uint8_t handBackStep = 0;  // 0 power, 1 mode
  uint32_t lastStatusMs = 0;
};

std::array<std::optional<Runtime>, kUnitCount> g_runtime;

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

// Mode A: the unit's programme, and handing control back to the unit's own schedule.
void runSchedule(Runtime& rt) {
  const uint32_t now = nowMs();
  if (const uint32_t v = scheduleVersion(); v != rt.scheduleVersion) {
    copySchedule(rt.schedule);
    rt.scheduleVersion = v;
    rt.scheduler.configChanged();
  }
  const bool idle = rt.monitor.job().state != policy::JobState::kRunning;
  const auto& state = rt.monitor.state();
  schedule::UnitScheduler::Inputs in;
  in.config = &rt.schedule;
  in.unit = rt.index;
  in.controllerMode = controllerMode();
  in.clockSynced = timeSynced();
  in.now = in.clockSynced ? localNow() : schedule::LocalTime{};
  in.state = &state;
  in.nowMs = now;
  in.jobIdle = idle;
  if (const auto request = rt.scheduler.tick(in)) {
    rt.monitor.submit(rt.nextScheduleJob++, *request, schedule::kSchedulerUser.data(), now);
  } else if (idle && rt.handBackJob == 0 && controlEnabled() && handBackPending(rt.index) &&
             state.link.online && state.hasData(poll::BatchId::kConfig) &&
             state.hasData(poll::BatchId::kCoilConfig) &&
             state.hasData(poll::BatchId::kCirculationDamper) &&
             static_cast<int32_t>(now - rt.handBackRetryMs) >= 0) {
    // (after the configuration is read: the policy would refuse the write before that)
    const policy::ControlRequest back{
        policy::Action::kSetSource, 1,
        rt.handBackStep == 0 ? policy::Parameter::kPower : policy::Parameter::kMode, 0};
    rt.handBackJob = rt.nextHandBackJob++;
    rt.monitor.submit(rt.handBackJob, back, kHandBackUser, now);
  }
  if (now - rt.lastStatusMs >= 2000U) {
    rt.lastStatusMs = now;
    publishScheduleStatus(rt.index, rt.scheduler.status(in));
  }
}

void run(void* arg) {
  auto& rt = *static_cast<Runtime*>(arg);
  registerUnitTask(rt.index, xTaskGetCurrentTaskHandle());
  rt.monitor.setControlEnabled(controlEnabled());
  waitForWifi(UINT32_MAX);
  rt.monitor.start(nowMs());
  uint32_t published = 0;
  bool wasOnline = false;
  uint32_t reportedJob = 0;
  std::array<uint32_t, 2> publishedUntil{};
  auto reportedState = policy::JobState::kIdle;
  for (;;) {
    if (rt.stop.load()) {
      // Closing sends a FIN, so the unit frees its only Modbus TCP connection slot now. After a
      // reset without it, the unit keeps the dead connection and refuses ours for minutes.
      rt.client.close();
      rt.stopped.store(true);
      vTaskSuspend(nullptr);
    }
    PendingRequest pending;
    if (takeRequest(rt.index, pending)) {
      rt.monitor.submit(pending.id, pending.request, pending.user.data(), nowMs());
    }
    const uint32_t waitMs = rt.monitor.step(nowMs());
    const policy::JobStatus& job = rt.monitor.job();
    if (job.id != 0 && (job.id != reportedJob || job.state != reportedState)) {
      reportJob(rt.index, job);
      reportedJob = job.id;
      reportedState = job.state;
      if (job.finished()) {
        rt.scheduler.onJobFinished(job);
        if (job.id == rt.handBackJob) {
          rt.handBackJob = 0;
          if (job.state != policy::JobState::kSucceeded) {
            rt.handBackRetryMs = nowMs() + 60'000U;  // try again in a minute
          } else if (++rt.handBackStep == 2) {
            rt.handBackStep = 0;
            handBackDone(rt.index);
          }
        }
      }
    }
    runSchedule(rt);
    const uint32_t now = nowMs();
    std::array<uint32_t, 2> until{};
    for (std::size_t p = 0; p < until.size(); ++p) {
      const uint32_t left = rt.monitor.overrideRemainingS(
          p == 0 ? policy::Parameter::kPower : policy::Parameter::kMode, now);
      until.at(p) = left > 0 ? now + left * 1000U : 0;
    }
    // Publish when a timer starts or stops (not on every tick: the end time doesn't move).
    bool changed = false;
    for (std::size_t p = 0; p < until.size(); ++p) {
      changed = changed || ((until.at(p) == 0) != (publishedUntil.at(p) == 0));
    }
    if (changed) {
      publishOverrides(rt.index, until);
      publishedUntil = until;
    }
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
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(waitMs > 0 ? waitMs : 1));  // stopUnitTasks wakes it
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
      xTaskCreate(run, index == 0 ? "unit1" : "unit2", kStackBytes, &*slot, 5, &slot->task);
  return ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

void stopUnitTasks(uint32_t timeoutMs) {
  for (auto& slot : g_runtime) {
    if (slot && slot->task != nullptr) {
      slot->stop.store(true);
      xTaskNotifyGive(slot->task);
    }
  }
  // A task in the middle of a request finishes it first (bounded by the socket timeout).
  const uint32_t deadline = nowMs() + timeoutMs;
  for (const auto& slot : g_runtime) {
    while (slot && slot->task != nullptr && !slot->stopped.load() &&
           static_cast<int32_t>(deadline - nowMs()) > 0) {
      vTaskDelay(pdMS_TO_TICKS(20));
    }
  }
  vTaskDelay(pdMS_TO_TICKS(200));  // lets lwIP send the FINs before the caller resets
}

void restartDevice() {
  ESP_LOGI(kTag, "closing the unit connections before restarting");
  stopUnitTasks(3000);
  esp_restart();
}

}  // namespace atrea::platform
