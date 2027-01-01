// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/auth_store.hpp"

#include <array>

#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "sdkconfig.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "auth";
constexpr const char* kNamespace = "auth";
constexpr const char* kKey = "users";

bool save(const webapi::UserStore& users) {
  std::array<uint8_t, webapi::UserStore::kSerializedMax> blob{};
  const std::size_t size = users.serialize(blob.data(), blob.size());
  nvs_handle_t h = 0;
  if (size == 0 || nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) {
    return false;
  }
  const bool ok = nvs_set_blob(h, kKey, blob.data(), size) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  return ok;
}

}  // namespace

std::size_t loadAccounts(webapi::UserStore& users) {
  nvs_handle_t h = 0;
  if (nvs_open(kNamespace, NVS_READONLY, &h) == ESP_OK) {
    std::array<uint8_t, webapi::UserStore::kSerializedMax> blob{};
    std::size_t size = blob.size();
    if (nvs_get_blob(h, kKey, blob.data(), &size) == ESP_OK &&
        !users.deserialize(blob.data(), size)) {
      ESP_LOGE(kTag, "stored accounts are invalid and were ignored");
    }
    nvs_close(h);
  }
  if (!users.empty()) {
    return users.size();
  }
  constexpr const char* kPassword = CONFIG_ATREA_ADMIN_PASSWORD;
  if (kPassword[0] == '\0') {
    ESP_LOGW(kTag,
             "no accounts: set CONFIG_ATREA_ADMIN_PASSWORD in sdkconfig.local (development)"
             " until the setup access point exists");
    return 0;
  }
  const auto problem = webapi::checkPasswordPolicy(CONFIG_ATREA_ADMIN_USERNAME, kPassword);
  if (problem != webapi::PasswordProblem::kNone) {
    ESP_LOGE(kTag, "development admin password rejected: %s", webapi::toString(problem));
    return 0;
  }
  const int64_t start = esp_timer_get_time();
  const auto result = users.add(CONFIG_ATREA_ADMIN_USERNAME, kPassword, webapi::Role::kAdmin,
                                CONFIG_ATREA_PBKDF2_ITERATIONS);
  const auto elapsedMs = static_cast<long>((esp_timer_get_time() - start) / 1000);
  if (result != webapi::UserStore::Result::kOk || !save(users)) {
    ESP_LOGE(kTag, "could not create the admin account");
    return 0;
  }
  ESP_LOGI(kTag, "created admin account \"%s\" (PBKDF2 %d iterations took %ld ms)",
           CONFIG_ATREA_ADMIN_USERNAME, CONFIG_ATREA_PBKDF2_ITERATIONS, elapsedMs);
  return users.size();
}

}  // namespace atrea::platform
