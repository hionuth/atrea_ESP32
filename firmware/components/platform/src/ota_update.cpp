// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/ota_update.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>

#include "atrea/platform/unit_task.hpp"
#include "atrea/webapi/ota.hpp"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "sdkconfig.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "ota";
constexpr int kMaxTimeouts = 6;  // x the server's receive timeout (5 s)
constexpr int64_t kHealthyForUs = 60LL * 1000 * 1000;
constexpr int64_t kProbationUs = 5LL * 60 * 1000 * 1000;

#ifdef CONFIG_ATREA_OTA_SELFTEST_FAIL
constexpr bool kForceSelfTestFail = true;  // dev option: exercises the rollback
#else
constexpr bool kForceSelfTestFail = false;
#endif

std::atomic<bool> g_inProgress{false};
std::array<uint8_t, 4096> g_buffer{};  // the HTTPS server handles one request at a time

OtaOutcome fail(int status, std::string_view title, std::string_view detail = {}) {
  OtaOutcome o;
  o.status = status;
  o.title = title;
  o.detail = detail;
  return o;
}

// Reads up to `want` bytes; 0 on end of body or error.
std::size_t receive(httpd_req_t* req, uint8_t* out, std::size_t want) {
  for (int timeouts = 0; timeouts < kMaxTimeouts;) {
    const int n = httpd_req_recv(req, reinterpret_cast<char*>(out), want);  // NOLINT
    if (n == HTTPD_SOCK_ERR_TIMEOUT) {
      ++timeouts;
      continue;
    }
    return n > 0 ? static_cast<std::size_t>(n) : 0;
  }
  return 0;
}

// Reads the rest of a refused upload, so the browser gets the reply rather than a reset.
void drain(httpd_req_t* req, std::size_t remaining) {
  while (remaining > 0) {
    const std::size_t n = receive(req, g_buffer.data(), std::min(remaining, g_buffer.size()));
    if (n == 0) {
      return;
    }
    remaining -= n;
  }
}

class InProgress {
 public:
  InProgress() { g_inProgress.store(true); }
  ~InProgress() { g_inProgress.store(false); }
  InProgress(const InProgress&) = delete;
  InProgress& operator=(const InProgress&) = delete;
  InProgress(InProgress&&) = delete;
  InProgress& operator=(InProgress&&) = delete;
};

bool pendingVerify() {
  esp_ota_img_states_t state{};
  return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
         state == ESP_OTA_IMG_PENDING_VERIFY;
}

}  // namespace

OtaOutcome receiveFirmware(httpd_req_t* req, bool allowDowngrade) {
  const std::size_t total = req->content_len;
  const esp_partition_t* target = esp_ota_get_next_update_partition(nullptr);
  if (target == nullptr) {
    return fail(500, "No update partition");
  }
  if (total < webapi::kImageHeaderBytes) {
    drain(req, total);
    return fail(400, "Invalid firmware image", webapi::toString(webapi::OtaProblem::kNotAnImage));
  }

  // The header first: refuse the wrong file before erasing anything.
  std::size_t have = 0;
  while (have < webapi::kImageHeaderBytes) {
    const std::size_t n = receive(req, g_buffer.data() + have, webapi::kImageHeaderBytes - have);
    if (n == 0) {
      return fail(400, "Upload interrupted");
    }
    have += n;
  }
  const esp_app_desc_t* running = esp_app_get_description();
  const webapi::OtaPolicy policy{running->project_name, running->version, target->size,
                                 allowDowngrade};
  webapi::ImageInfo info;
  const webapi::OtaProblem problem =
      webapi::checkImage(g_buffer.data(), have, total, policy, &info);
  if (problem != webapi::OtaProblem::kNone) {
    drain(req, total - have);
    ESP_LOGW(kTag, "update refused: %s", webapi::toString(problem));
    return fail(problem == webapi::OtaProblem::kDowngrade ? 409 : 400, "Firmware refused",
                webapi::toString(problem));
  }

  const InProgress busy;
  ESP_LOGI(kTag, "receiving firmware %s (%u bytes) into %s", info.version.data(),
           static_cast<unsigned>(total), target->label);
  esp_ota_handle_t handle = 0;
  if (esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &handle) != ESP_OK) {
    drain(req, total - have);
    return fail(500, "Could not start the update");
  }
  std::size_t written = 0;
  std::size_t chunk = have;  // the header is the first chunk
  while (true) {
    if (esp_ota_write(handle, g_buffer.data(), chunk) != ESP_OK) {
      esp_ota_abort(handle);
      drain(req, total - written - chunk);
      return fail(500, "Could not write the update");
    }
    written += chunk;
    if (written >= total) {
      break;
    }
    chunk = receive(req, g_buffer.data(), std::min(total - written, g_buffer.size()));
    if (chunk == 0) {
      esp_ota_abort(handle);
      return fail(400, "Upload interrupted");
    }
  }

  // Verifies the image, including its signature (CONFIG_SECURE_SIGNED_ON_UPDATE_NO_SECURE_BOOT).
  const esp_err_t end = esp_ota_end(handle);
  if (end == ESP_ERR_OTA_VALIDATE_FAILED) {
    ESP_LOGW(kTag, "update refused: image verification (signature) failed");
    return fail(400, "Firmware refused",
                "the signature check failed: the image isn't signed with this controller's key, "
                "or it is damaged");
  }
  if (end != ESP_OK || esp_ota_set_boot_partition(target) != ESP_OK) {
    ESP_LOGE(kTag, "update failed: %s", esp_err_to_name(end));
    return fail(500, "Could not finish the update");
  }
  ESP_LOGI(kTag, "firmware %s verified; it boots next and must pass the self-test",
           info.version.data());
  OtaOutcome ok;
  ok.status = 200;
  ok.version = info.version;
  return ok;
}

bool otaInProgress() { return g_inProgress.load(); }

void logOtaState() {
  const esp_app_desc_t* app = esp_app_get_description();
  if (pendingVerify()) {
    ESP_LOGW(kTag, "firmware %s is new: self-test running (rolls back if not healthy in 5 min)",
             app->version);
  }
}

void otaSelfTestTick(bool healthy) {
  static bool decided = false;
  static int64_t healthySinceUs = -1;
  if (decided) {
    return;
  }
  if (!pendingVerify()) {
    decided = true;
    return;
  }
  const int64_t now = esp_timer_get_time();
  if (healthy && !kForceSelfTestFail) {
    if (healthySinceUs < 0) {
      healthySinceUs = now;
    }
    if (now - healthySinceUs >= kHealthyForUs) {
      decided = true;
      if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
        ESP_LOGI(kTag, "self-test passed: firmware %s kept", esp_app_get_description()->version);
      }
      return;
    }
  } else {
    healthySinceUs = -1;
  }
  if (now >= kProbationUs) {
    decided = true;
    ESP_LOGE(kTag, "self-test failed: rolling back to the previous firmware");
    stopUnitTasks(3000);  // free the units' connection slots first, as for any restart
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
}

}  // namespace atrea::platform
