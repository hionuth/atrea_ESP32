// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/time_sync.hpp"

#include <atomic>
#include <cstdlib>
#include <ctime>

#include "esp_log.h"
#include "esp_netif_sntp.h"

namespace atrea::platform {
namespace {
constexpr const char* kTag = "time";
std::atomic<bool> g_synced{false};

void onSync(struct timeval* /*tv*/) {
  g_synced = true;
  const std::time_t now = std::time(nullptr);
  std::tm local{};
  localtime_r(&now, &local);
  char text[32];  // NOLINT(cppcoreguidelines-avoid-c-arrays)
  std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S %Z", &local);
  ESP_LOGI(kTag, "time synced: %s", text);
}
}  // namespace

void startTimeSync(const char* posixTimezone) {
  setenv("TZ", posixTimezone, 1);  // NOLINT(concurrency-mt-unsafe): called once at start-up
  tzset();
  esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
  config.sync_cb = onSync;
  esp_netif_sntp_init(&config);
}

bool timeSynced() { return g_synced.load(); }

}  // namespace atrea::platform
