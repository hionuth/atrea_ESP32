// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/diagnostics.hpp"

#include <algorithm>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "atrea/diag/log_ring.hpp"
#include "atrea/platform/wifi.hpp"
#include "esp_app_desc.h"
#include "esp_core_dump.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "diag";
constexpr std::size_t kLogBytes = 8 * 1024;  // about 100 lines; the API reply holds 8 KB

diag::LogRing<kLogBytes> g_ring;
portMUX_TYPE g_ringLock = portMUX_INITIALIZER_UNLOCKED;
vprintf_like_t g_serial = nullptr;  // the previous log sink (UART)

// Every ESP_LOGx line passes through here, from any task. Keep it short: format into a small
// buffer on the caller's stack and copy it into the ring under a spinlock.
int logSink(const char* format, va_list args) {
  va_list copy;
  va_copy(copy, args);
  std::array<char, 192> line{};
  const int n = std::vsnprintf(line.data(), line.size(), format, copy);
  va_end(copy);
  if (n > 0) {
    const auto len = std::min(static_cast<std::size_t>(n), line.size() - 1);
    taskENTER_CRITICAL(&g_ringLock);
    g_ring.append(std::string_view(line.data(), len));
    if (static_cast<std::size_t>(n) >= line.size()) {
      g_ring.append("…\n");  // cut: long lines are rare (e.g. the boot banner)
    }
    taskEXIT_CRITICAL(&g_ringLock);
  }
  return g_serial != nullptr ? g_serial(format, args) : n;
}

const char* resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:
      return "power on";
    case ESP_RST_SW:
      return "software restart";
    case ESP_RST_PANIC:
      return "crash (panic)";
    case ESP_RST_INT_WDT:
      return "interrupt watchdog";
    case ESP_RST_TASK_WDT:
      return "task watchdog";
    case ESP_RST_WDT:
      return "other watchdog";
    case ESP_RST_BROWNOUT:
      return "brownout (power supply)";
    case ESP_RST_DEEPSLEEP:
      return "deep sleep";
    case ESP_RST_EXT:
      return "external reset";
    default:
      return "unknown";
  }
}

class PlatformDiagnostics final : public webapi::DiagnosticsHandler {
 public:
  webapi::DiagInfo info() override {
    webapi::DiagInfo d;
    d.resetReason = resetReason();
    const esp_partition_t* running = esp_ota_get_running_partition();
    d.partition = running != nullptr ? running->label : "";
    const esp_app_desc_t* app = esp_app_get_description();
    static constexpr std::string_view kHex = "0123456789abcdef";
    for (std::size_t i = 0; i < 8; ++i) {
      d.build.at(2 * i) = kHex[app->app_elf_sha256[i] >> 4U];
      d.build.at(2 * i + 1) = kHex[app->app_elf_sha256[i] & 0xFU];
    }
    d.largestFreeBlock = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
    d.taskCount = uxTaskGetNumberOfTasks();
    d.ipv4 = wifiIpv4();
    return d;
  }

  std::optional<webapi::CrashSummary> crash() override {
    std::size_t address = 0;
    std::size_t size = 0;
    if (esp_core_dump_image_get(&address, &size) != ESP_OK) {
      return std::nullopt;  // none stored (or the partition is blank)
    }
    webapi::CrashSummary c;
    c.sizeBytes = static_cast<uint32_t>(size);
    esp_core_dump_summary_t summary{};
    if (esp_core_dump_get_summary(&summary) == ESP_OK) {
      std::memcpy(c.task.data(), summary.exc_task,
                  std::min(sizeof(summary.exc_task), c.task.size() - 1));
      c.pc = summary.exc_pc;
      c.depth = static_cast<uint8_t>(std::min<uint32_t>(summary.exc_bt_info.depth, 16));
      std::copy_n(summary.exc_bt_info.bt, c.depth, c.backtrace.begin());
      c.corrupted = summary.exc_bt_info.corrupted;
    } else {
      c.corrupted = true;  // a dump exists but can't be read as a summary
    }
    return c;
  }

  bool eraseCrash() override {
    std::size_t address = 0;
    std::size_t size = 0;
    if (esp_core_dump_image_get(&address, &size) != ESP_OK) {
      return false;
    }
    const bool erased = esp_core_dump_image_erase() == ESP_OK;
    if (erased) {
      ESP_LOGI(kTag, "crash report erased");
    }
    return erased;
  }

  std::size_t copyLogs(char* out, std::size_t capacity) override {
    // Under the lock; copying 8 KB takes well under a millisecond.
    taskENTER_CRITICAL(&g_ringLock);
    const std::size_t n = g_ring.copyNewest(out, capacity);
    taskEXIT_CRITICAL(&g_ringLock);
    return n;
  }
};

PlatformDiagnostics g_diagnostics;

}  // namespace

void startLogCapture() { g_serial = esp_log_set_vprintf(logSink); }

webapi::DiagnosticsHandler& diagnostics() { return g_diagnostics; }

esp_err_t sendCoreDump(httpd_req_t* req) {
  std::size_t address = 0;
  std::size_t size = 0;
  if (esp_core_dump_image_get(&address, &size) != ESP_OK) {
    httpd_resp_set_status(req, "404 Not Found");
    httpd_resp_set_type(req, "application/problem+json");
    return httpd_resp_sendstr(
        req, R"({"type":"about:blank","title":"No crash report stored","status":404})");
  }
  httpd_resp_set_type(req, "application/octet-stream");
  httpd_resp_set_hdr(req, "Content-Disposition", "attachment; filename=\"atrea-coredump.elf\"");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  std::array<uint8_t, 1024> chunk{};
  for (std::size_t sent = 0; sent < size;) {
    const std::size_t n = std::min(chunk.size(), size - sent);
    if (esp_flash_read(nullptr, chunk.data(), address + sent, n) != ESP_OK ||
        httpd_resp_send_chunk(req, reinterpret_cast<const char*>(chunk.data()),  // NOLINT
                              static_cast<ssize_t>(n)) != ESP_OK) {
      httpd_resp_send_chunk(req, nullptr, 0);
      return ESP_FAIL;
    }
    sent += n;
  }
  return httpd_resp_send_chunk(req, nullptr, 0);
}

}  // namespace atrea::platform
