// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/control_service.hpp"

#include <algorithm>
#include <cstring>
#include <ctime>

#include "atrea/platform/config_store.hpp"
#include "atrea/platform/time_sync.hpp"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include "nvs.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "control";
constexpr const char* kAuditNamespace = "audit";
constexpr std::size_t kAuditEntries = 50;
using Audit = policy::AuditLog<kAuditEntries>;

struct Slot {
  bool pending = false;
  PendingRequest request;
  policy::JobStatus last;  // the unit's latest job (running or finished)
  uint32_t auditedId = 0;
  TaskHandle_t task = nullptr;
};

SemaphoreHandle_t g_mutex = nullptr;
std::array<Slot, kUnitCount> g_slots{};
uint32_t g_nextId = 0;
Audit g_audit;
bool g_controlEnabled = false;

class Lock {
 public:
  Lock() { xSemaphoreTake(g_mutex, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_mutex); }
  Lock(const Lock&) = delete;
  Lock& operator=(const Lock&) = delete;
  Lock(Lock&&) = delete;
  Lock& operator=(Lock&&) = delete;
};

// Called with the mutex held: the blob is shared, and saves are rare (one per finished job).
void saveAudit(const Audit& audit) {
  static std::array<uint8_t, Audit::kSerializedMax> blob{};
  const std::size_t n = audit.serialize(blob.data(), blob.size());
  nvs_handle_t h = 0;
  if (n == 0 || nvs_open(kAuditNamespace, NVS_READWRITE, &h) != ESP_OK) {
    return;
  }
  if (nvs_set_blob(h, "log", blob.data(), n) != ESP_OK || nvs_commit(h) != ESP_OK) {
    ESP_LOGW(kTag, "audit log not saved");
  }
  nvs_close(h);
}

class PlatformControl final : public webapi::ControlHandler {
 public:
  Submit submit(std::size_t unit, const policy::ControlRequest& request, std::string_view user,
                uint32_t& jobId) override {
    TaskHandle_t task = nullptr;
    {
      const Lock lock;
      Slot& slot = g_slots.at(unit);
      if (slot.pending || slot.last.state == policy::JobState::kRunning) {
        return Submit::kBusy;
      }
      jobId = ++g_nextId;
      slot.pending = true;
      slot.request = PendingRequest{};
      slot.request.id = jobId;
      slot.request.request = request;
      std::memcpy(slot.request.user.data(), user.data(),
                  std::min(user.size(), slot.request.user.size() - 1));
      // Visible as running at once; the unit task replaces it with the real status.
      slot.last = policy::JobStatus{};
      slot.last.id = jobId;
      slot.last.state = policy::JobState::kRunning;
      slot.last.request = request;
      slot.last.user = slot.request.user;
      task = slot.task;
    }
    if (task != nullptr) {
      xTaskNotifyGive(task);  // wake the unit task now rather than at its next poll
    }
    return Submit::kQueued;
  }

  std::optional<policy::JobStatus> job(uint32_t id) override {
    const Lock lock;
    const auto* it = std::find_if(g_slots.begin(), g_slots.end(),
                                  [id](const Slot& s) { return id != 0 && s.last.id == id; });
    return it != g_slots.end() ? std::optional<policy::JobStatus>(it->last) : std::nullopt;
  }

  std::size_t audit(policy::AuditEntry* out, std::size_t max) override {
    const Lock lock;
    const std::size_t n = std::min(max, g_audit.size());
    for (std::size_t i = 0; i < n; ++i) {
      out[i] = g_audit.newest(i);  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    }
    return n;
  }
};

PlatformControl g_handler;

}  // namespace

void initControl(bool enabled) {
  g_mutex = xSemaphoreCreateMutex();
  g_controlEnabled = enabled;
  nvs_handle_t h = 0;
  if (nvs_open(kAuditNamespace, NVS_READONLY, &h) == ESP_OK) {
    static std::array<uint8_t, Audit::kSerializedMax> blob{};
    std::size_t size = blob.size();
    if (nvs_get_blob(h, "log", blob.data(), &size) == ESP_OK &&
        !g_audit.deserialize(blob.data(), size)) {
      ESP_LOGW(kTag, "stored audit log unreadable; starting a new one");
    }
    nvs_close(h);
  }
  ESP_LOGI(kTag, "control of the units is %s; %u audit entries",
           enabled ? "ENABLED" : "off (read-only)", static_cast<unsigned>(g_audit.size()));
}

bool controlEnabled() { return g_controlEnabled; }

webapi::ControlHandler& controlHandler() { return g_handler; }

void registerUnitTask(std::size_t unit, TaskHandle_t task) {
  const Lock lock;
  g_slots.at(unit).task = task;
}

bool takeRequest(std::size_t unit, PendingRequest& out) {
  const Lock lock;
  Slot& slot = g_slots.at(unit);
  if (!slot.pending) {
    return false;
  }
  out = slot.request;
  slot.pending = false;
  return true;
}

void reportJob(std::size_t unit, const policy::JobStatus& status) {
  bool audited = false;
  {
    const Lock lock;
    Slot& slot = g_slots.at(unit);
    slot.last = status;
    if (status.finished() && status.id != 0 && slot.auditedId != status.id) {
      slot.auditedId = status.id;
      policy::AuditEntry e;
      e.epochS = timeSynced() ? static_cast<uint32_t>(std::time(nullptr)) : 0;
      e.uptimeS = static_cast<uint32_t>(esp_timer_get_time() / 1'000'000);
      std::memcpy(e.user.data(), status.user.data(), e.user.size() - 1);
      e.unit = static_cast<uint8_t>(unit + 1);
      e.action = static_cast<uint8_t>(status.request.action);
      e.parameter = static_cast<uint8_t>(status.request.parameter);
      e.result = static_cast<uint8_t>(status.state);
      e.value = status.request.value;
      e.previous = status.previous;
      g_audit.add(e);
      saveAudit(g_audit);
      audited = true;
    }
  }
  if (audited) {
    ESP_LOGI(kTag, "unit %u: %s %u by %s: %s%s%s", static_cast<unsigned>(unit + 1),
             policy::toString(status.request.action), status.request.value, status.user.data(),
             policy::toString(status.state), status.reason[0] != '\0' ? ", " : "", status.reason);
  }
}

}  // namespace atrea::platform
