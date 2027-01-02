// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/config_store.hpp"

#include <cstring>

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "config";
constexpr const char* kNamespace = "atrea";

template <std::size_t N>
void copy(std::array<char, N>& out, const char* value) {
  out.fill('\0');
  std::strncpy(out.data(), value, N - 1);
}

template <std::size_t N>
void loadString(nvs_handle_t h, const char* key, std::array<char, N>& out) {
  std::size_t length = N;
  std::array<char, N> value{};
  if (nvs_get_str(h, key, value.data(), &length) == ESP_OK) {
    out = value;
  }
}

// NVS keys are limited to 15 characters.
void unitKey(std::array<char, 16>& key, std::size_t unit, const char* field) {
  key.fill('\0');
  key[0] = 'u';
  key[1] = static_cast<char>('1' + unit);
  key[2] = '_';
  std::strncpy(&key[3], field, key.size() - 4);
}

}  // namespace

esp_err_t initStorage() {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_LOGW(kTag, "NVS format changed, erasing");
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  return err;
}

DeviceConfig loadConfig() {
  DeviceConfig c;
  copy(c.wifiSsid, CONFIG_ATREA_WIFI_SSID);
  copy(c.wifiPassword, CONFIG_ATREA_WIFI_PASSWORD);
  copy(c.units[0].name, CONFIG_ATREA_UNIT1_NAME);
  copy(c.units[0].host, CONFIG_ATREA_UNIT1_HOST);
  c.units[0].port = CONFIG_ATREA_UNIT1_PORT;
  copy(c.units[1].name, CONFIG_ATREA_UNIT2_NAME);
  copy(c.units[1].host, CONFIG_ATREA_UNIT2_HOST);
  c.units[1].port = CONFIG_ATREA_UNIT2_PORT;
  c.pollSpacingMs = CONFIG_ATREA_POLL_SPACING_MS;
  copy(c.timezone, CONFIG_ATREA_TIMEZONE);

  nvs_handle_t h = 0;
  if (nvs_open(kNamespace, NVS_READONLY, &h) != ESP_OK) {
    ESP_LOGI(kTag, "no stored configuration, using build defaults");
    return c;
  }
  loadString(h, "wifi_ssid", c.wifiSsid);
  loadString(h, "wifi_pass", c.wifiPassword);
  loadString(h, "tz", c.timezone);
  uint32_t spacing = 0;
  uint8_t control = 0;
  if (nvs_get_u8(h, "control", &control) == ESP_OK) {
    c.controlEnabled = control == 1;
  }
  uint8_t scheduleMode = 0;
  if (nvs_get_u8(h, "sched_mode", &scheduleMode) == ESP_OK && scheduleMode <= 1) {
    c.scheduleMode = scheduleMode;
  }
  if (nvs_get_u32(h, "spacing_ms", &spacing) == ESP_OK && spacing >= 200) {
    c.pollSpacingMs = spacing;
  }
  std::array<char, 16> key{};
  for (std::size_t i = 0; i < kUnitCount; ++i) {
    unitKey(key, i, "name");
    loadString(h, key.data(), c.units[i].name);
    unitKey(key, i, "host");
    loadString(h, key.data(), c.units[i].host);
    unitKey(key, i, "port");
    uint16_t port = 0;
    if (nvs_get_u16(h, key.data(), &port) == ESP_OK && port != 0) {
      c.units[i].port = port;
    }
  }
  nvs_close(h);
  return c;
}

esp_err_t saveConfig(const DeviceConfig& c) {
  nvs_handle_t h = 0;
  esp_err_t err = nvs_open(kNamespace, NVS_READWRITE, &h);
  if (err != ESP_OK) {
    return err;
  }
  std::array<char, 16> key{};
  err = nvs_set_str(h, "wifi_ssid", c.wifiSsid.data());
  if (err == ESP_OK) {
    err = nvs_set_str(h, "wifi_pass", c.wifiPassword.data());
  }
  if (err == ESP_OK) {
    err = nvs_set_str(h, "tz", c.timezone.data());
  }
  if (err == ESP_OK) {
    err = nvs_set_u32(h, "spacing_ms", c.pollSpacingMs);
  }
  if (err == ESP_OK) {
    err = nvs_set_u8(h, "control", c.controlEnabled ? 1 : 0);
  }
  if (err == ESP_OK) {
    err = nvs_set_u8(h, "sched_mode", c.scheduleMode);
  }
  for (std::size_t i = 0; i < kUnitCount && err == ESP_OK; ++i) {
    unitKey(key, i, "name");
    err = nvs_set_str(h, key.data(), c.units[i].name.data());
    if (err == ESP_OK) {
      unitKey(key, i, "host");
      err = nvs_set_str(h, key.data(), c.units[i].host.data());
    }
    if (err == ESP_OK) {
      unitKey(key, i, "port");
      err = nvs_set_u16(h, key.data(), c.units[i].port);
    }
  }
  if (err == ESP_OK) {
    err = nvs_commit(h);
  }
  nvs_close(h);
  return err;
}

esp_err_t eraseConfig() {
  // Factory reset wipes the configuration, the accounts and the TLS identity (found on the
  // device: only the configuration was erased, so a forgotten password couldn't be recovered).
  for (const char* ns : {kNamespace, "auth", "tls", "audit"}) {
    nvs_handle_t h = 0;
    esp_err_t err = nvs_open(ns, NVS_READWRITE, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
      continue;  // nothing stored yet
    }
    if (err == ESP_OK) {
      err = nvs_erase_all(h);
      if (err == ESP_OK) {
        err = nvs_commit(h);
      }
      nvs_close(h);
    }
    if (err != ESP_OK) {
      return err;
    }
  }
  return ESP_OK;
}

}  // namespace atrea::platform
