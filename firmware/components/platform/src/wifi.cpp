// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/wifi.hpp"

#include <algorithm>
#include <cstring>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "wifi";
constexpr EventBits_t kConnectedBit = BIT0;
constexpr uint32_t kMinBackoffMs = 1000;
constexpr uint32_t kMaxBackoffMs = 60000;

EventGroupHandle_t g_events = nullptr;
esp_timer_handle_t g_retryTimer = nullptr;
uint32_t g_backoffMs = kMinBackoffMs;

void retry(void* /*arg*/) { esp_wifi_connect(); }

void onEvent(void* /*arg*/, esp_event_base_t base, int32_t id, void* data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
    xEventGroupClearBits(g_events, kConnectedBit);
    const auto* info = static_cast<wifi_event_sta_disconnected_t*>(data);
    ESP_LOGW(kTag, "disconnected (reason %d), retrying in %lu ms", info->reason,
             static_cast<unsigned long>(g_backoffMs));
    esp_timer_start_once(g_retryTimer, static_cast<uint64_t>(g_backoffMs) * 1000U);
    g_backoffMs = std::min(kMaxBackoffMs, g_backoffMs * 2);
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    const auto* got = static_cast<ip_event_got_ip_t*>(data);
    ESP_LOGI(kTag, "connected, address " IPSTR, IP2STR(&got->ip_info.ip));
    g_backoffMs = kMinBackoffMs;
    xEventGroupSetBits(g_events, kConnectedBit);
  }
}

}  // namespace

esp_err_t startWifi(const char* ssid, const char* password) {
  g_events = xEventGroupCreate();
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  esp_netif_t* netif = esp_netif_create_default_wifi_sta();
  esp_netif_set_hostname(netif, "atrea");

  const esp_timer_create_args_t timerArgs{retry, nullptr, ESP_TIMER_TASK, "wifi_retry", false};
  ESP_ERROR_CHECK(esp_timer_create(&timerArgs, &g_retryTimer));

  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&init));
  ESP_ERROR_CHECK(
      esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onEvent, nullptr, nullptr));
  ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onEvent,
                                                      nullptr, nullptr));

  wifi_config_t config{};
  std::strncpy(reinterpret_cast<char*>(config.sta.ssid), ssid, sizeof(config.sta.ssid));
  std::strncpy(reinterpret_cast<char*>(config.sta.password), password, sizeof(config.sta.password));
  config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;  // refuse open and WEP networks
  config.sta.pmf_cfg.capable = true;
  config.sta.pmf_cfg.required = false;

  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &config));
  ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_MIN_MODEM));
  ESP_LOGI(kTag, "connecting to \"%s\"", ssid);  // never log the password
  return esp_wifi_start();
}

bool waitForWifi(uint32_t timeoutMs) {
  if (g_events == nullptr) {
    return false;
  }
  const EventBits_t bits =
      xEventGroupWaitBits(g_events, kConnectedBit, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeoutMs));
  return (bits & kConnectedBit) != 0;
}

bool wifiConnected() {
  return g_events != nullptr && (xEventGroupGetBits(g_events) & kConnectedBit) != 0;
}

int8_t wifiRssi() {
  wifi_ap_record_t ap{};
  return wifiConnected() && esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
}

}  // namespace atrea::platform
