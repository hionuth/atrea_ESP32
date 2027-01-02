// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/wifi.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "wifi";
constexpr EventBits_t kConnectedBit = BIT0;
constexpr uint32_t kMinBackoffMs = 1000;
constexpr uint32_t kMaxBackoffMs = 60000;

EventGroupHandle_t g_events = nullptr;
esp_timer_handle_t g_retryTimer = nullptr;
uint32_t g_backoffMs = kMinBackoffMs;
std::atomic<uint32_t> g_ipv4{0};  // station address, host byte order; 0 = none
bool g_reconnect = false;         // only in station mode; the setup AP's station just scans

void retry(void* /*arg*/) { esp_wifi_connect(); }

void onEvent(void* /*arg*/, esp_event_base_t base, int32_t id, void* data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START && g_reconnect) {
    esp_wifi_connect();
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED && g_reconnect) {
    xEventGroupClearBits(g_events, kConnectedBit);
    const auto* info = static_cast<wifi_event_sta_disconnected_t*>(data);
    ESP_LOGW(kTag, "disconnected (reason %d), retrying in %lu ms", info->reason,
             static_cast<unsigned long>(g_backoffMs));
    esp_timer_start_once(g_retryTimer, static_cast<uint64_t>(g_backoffMs) * 1000U);
    g_backoffMs = std::min(kMaxBackoffMs, g_backoffMs * 2);
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    const auto* got = static_cast<ip_event_got_ip_t*>(data);
    ESP_LOGI(kTag, "connected, address " IPSTR, IP2STR(&got->ip_info.ip));
    g_ipv4.store((static_cast<uint32_t>(esp_ip4_addr1(&got->ip_info.ip)) << 24U) |
                 (static_cast<uint32_t>(esp_ip4_addr2(&got->ip_info.ip)) << 16U) |
                 (static_cast<uint32_t>(esp_ip4_addr3(&got->ip_info.ip)) << 8U) |
                 static_cast<uint32_t>(esp_ip4_addr4(&got->ip_info.ip)));
    g_backoffMs = kMinBackoffMs;
    xEventGroupSetBits(g_events, kConnectedBit);
  } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
    ESP_LOGI(kTag, "setup client connected to the access point");
  }
}

template <std::size_t N>
void copyField(uint8_t (&field)[N],
               const char* value) {  // NOLINT(cppcoreguidelines-avoid-c-arrays)
  std::memset(field, 0, N);
  std::memcpy(field, value, std::min(std::strlen(value), N));
}

}  // namespace

esp_err_t initNetwork() {
  g_events = xEventGroupCreate();
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  const esp_timer_create_args_t timerArgs{retry, nullptr, ESP_TIMER_TASK, "wifi_retry", false};
  ESP_ERROR_CHECK(esp_timer_create(&timerArgs, &g_retryTimer));
  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&init));
  ESP_ERROR_CHECK(
      esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, onEvent, nullptr, nullptr));
  return esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, onEvent, nullptr,
                                             nullptr);
}

esp_err_t startStation(const char* ssid, const char* password) {
  esp_netif_t* netif = esp_netif_create_default_wifi_sta();
  esp_netif_set_hostname(netif, "atrea");
  wifi_config_t config{};
  copyField(config.sta.ssid, ssid);
  copyField(config.sta.password, password);
  config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;  // refuse open and WEP networks
  config.sta.pmf_cfg.capable = true;
  config.sta.pmf_cfg.required = false;
  g_reconnect = true;
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &config));
  ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_MIN_MODEM));
  ESP_LOGI(kTag, "connecting to \"%s\"", ssid);  // never log the password
  return esp_wifi_start();
}

namespace {

bool g_apNetifCreated = false;

// Configures the open setup access point (ADR-0011) on the AP interface.
esp_err_t configureSetupAp(char* ssidOut, std::size_t ssidSize) {
  if (!g_apNetifCreated) {
    esp_netif_create_default_wifi_ap();
    g_apNetifCreated = true;
  }
  std::array<uint8_t, 6> mac{};
  esp_read_mac(mac.data(), ESP_MAC_WIFI_SOFTAP);
  std::snprintf(ssidOut, ssidSize, "Atrea-Setup-%02X%02X", mac[4], mac[5]);  // NOLINT
  wifi_config_t ap{};
  copyField(ap.ap.ssid, ssidOut);
  ap.ap.ssid_len = static_cast<uint8_t>(std::strlen(ssidOut));
  ap.ap.channel = 1;
  ap.ap.max_connection = 2;
  ap.ap.authmode = WIFI_AUTH_OPEN;  // protected by the button confirmation instead (ADR-0011)
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
  return esp_wifi_set_config(WIFI_IF_AP, &ap);
}

}  // namespace

esp_err_t startSetupAccessPoint(char* ssidOut, std::size_t ssidSize) {
  esp_netif_create_default_wifi_sta();  // idle station, for scanning only
  g_reconnect = false;
  ESP_ERROR_CHECK(configureSetupAp(ssidOut, ssidSize));
  return esp_wifi_start();
}

esp_err_t openFallbackAccessPoint(char* ssidOut, std::size_t ssidSize) {
  return configureSetupAp(ssidOut, ssidSize);  // the station keeps reconnecting meanwhile
}

esp_err_t closeFallbackAccessPoint() { return esp_wifi_set_mode(WIFI_MODE_STA); }

std::size_t scanNetworks(webapi::WifiNetwork* out, std::size_t max) {
  // A station that is busy connecting can't scan (ESP_ERR_WIFI_STATE): pause the retries, drop
  // the attempt in progress, and try again for a moment while the station settles.
  const bool reconnecting = g_reconnect;
  if (reconnecting) {
    g_reconnect = false;
    esp_timer_stop(g_retryTimer);
    esp_wifi_disconnect();
  }
  esp_err_t err = ESP_FAIL;
  for (int attempt = 0; attempt < 10; ++attempt) {
    err = esp_wifi_scan_start(nullptr, true);
    if (err != ESP_ERR_WIFI_STATE) {
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(200));
  }
  if (reconnecting) {  // resume through the retry timer, with the usual back-off reset
    g_reconnect = true;
    g_backoffMs = kMinBackoffMs;
    esp_timer_start_once(g_retryTimer, 500'000);
  }
  if (err != ESP_OK) {
    ESP_LOGW(kTag, "Wi-Fi scan failed: %s", esp_err_to_name(err));
    return 0;
  }
  std::array<wifi_ap_record_t, 20> records{};
  auto count = static_cast<uint16_t>(records.size());
  if (esp_wifi_scan_get_ap_records(&count, records.data()) != ESP_OK) {
    return 0;
  }
  std::sort(records.begin(), records.begin() + count,
            [](const wifi_ap_record_t& a, const wifi_ap_record_t& b) { return a.rssi > b.rssi; });
  std::size_t n = 0;
  for (uint16_t i = 0; i < count && n < max; ++i) {
    const auto* ssid = reinterpret_cast<const char*>(records.at(i).ssid);  // NOLINT
    if (ssid[0] == '\0') {
      continue;  // hidden network
    }
    const bool duplicate =
        std::any_of(out, out + n, [ssid](const webapi::WifiNetwork& w) {  // NOLINT
          return std::strcmp(w.ssid.data(), ssid) == 0;
        });
    if (duplicate) {
      continue;  // same network on another access point: the strongest is already listed
    }
    webapi::WifiNetwork& w = out[n++];  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    std::strncpy(w.ssid.data(), ssid, w.ssid.size() - 1);
    w.rssi = records.at(i).rssi;
    w.open = records.at(i).authmode == WIFI_AUTH_OPEN;
  }
  ESP_LOGI(kTag, "Wi-Fi scan found %u networks", static_cast<unsigned>(n));
  return n;
}

uint32_t wifiIpv4() { return g_ipv4.load(); }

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
