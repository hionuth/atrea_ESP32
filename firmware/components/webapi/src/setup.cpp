// SPDX-License-Identifier: Apache-2.0
#include "atrea/webapi/setup.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <numeric>

#include "atrea/webapi/auth.hpp"
#include "cJSON.h"

namespace atrea::webapi {
namespace {

template <std::size_t N>
bool copyString(const cJSON* item, std::array<char, N>& out, std::size_t minLen) {
  if (cJSON_IsString(item) == 0 || item->valuestring == nullptr) {
    return false;
  }
  const std::size_t len = std::strlen(item->valuestring);
  if (len < minLen || len >= N) {
    return false;
  }
  out.fill('\0');
  std::memcpy(out.data(), item->valuestring, len);
  return true;
}

bool validIpv4(std::string_view s) {
  int parts = 0;
  while (!s.empty()) {
    const std::size_t dot = s.find('.');
    const std::string_view part = s.substr(0, dot);
    if (part.empty() || part.size() > 3 || !std::all_of(part.begin(), part.end(), [](char c) {
          return std::isdigit(static_cast<unsigned char>(c)) != 0;
        })) {
      return false;
    }
    const int value = std::accumulate(part.begin(), part.end(), 0,
                                      [](int acc, char c) { return acc * 10 + (c - '0'); });
    if (value > 255 || (part.size() > 1 && part.front() == '0')) {
      return false;
    }
    ++parts;
    if (dot == std::string_view::npos) {
      break;
    }
    s.remove_prefix(dot + 1);
    if (s.empty()) {
      return false;  // trailing dot
    }
  }
  return parts == 4;
}

SetupParse fail(SetupProblem problem, const char* detail) {
  SetupParse r;
  r.problem = problem;
  r.detail = detail;
  return r;
}

}  // namespace

bool validTimezone(std::string_view tz) {
  if (tz.empty() || tz.size() > 47 ||
      (std::isalpha(static_cast<unsigned char>(tz.front())) == 0 && tz.front() != '<')) {
    return false;
  }
  return std::all_of(tz.begin(), tz.end(), [](char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 ||
           std::string_view("+-,./:<>").find(c) != std::string_view::npos;
  });
}

bool validHost(std::string_view host) {
  if (host.empty() || host.size() > 63) {
    return false;
  }
  const bool numeric = std::all_of(host.begin(), host.end(), [](char c) {
    return std::isdigit(static_cast<unsigned char>(c)) != 0 || c == '.';
  });
  if (numeric) {
    return validIpv4(host);
  }
  while (!host.empty()) {
    const std::size_t dot = host.find('.');
    const std::string_view label = host.substr(0, dot);
    if (label.empty() || label.size() > 63 || label.front() == '-' || label.back() == '-' ||
        !std::all_of(label.begin(), label.end(), [](char c) {
          return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '-';
        })) {
      return false;
    }
    if (dot == std::string_view::npos) {
      break;
    }
    host.remove_prefix(dot + 1);
  }
  return true;
}

namespace {

SetupParse parseWifi(const cJSON* wifi, SetupConfig& c) {
  if (!copyString(cJSON_GetObjectItemCaseSensitive(wifi, "ssid"), c.wifiSsid, 1)) {
    return fail(SetupProblem::kWifiSsid, "Wi-Fi network name must have 1 to 32 characters");
  }
  if (!copyString(cJSON_GetObjectItemCaseSensitive(wifi, "password"), c.wifiPassword, 8)) {
    return fail(SetupProblem::kWifiPassword, "Wi-Fi password must have 8 to 64 characters (WPA2)");
  }
  return {};
}

bool emptyOrMissing(const cJSON* item) {
  return item == nullptr || (cJSON_IsString(item) != 0 && item->valuestring != nullptr &&
                             item->valuestring[0] == '\0');
}

SetupParse parseAdmin(const cJSON* admin, SetupConfig& c, bool accountsExist) {
  if (accountsExist && emptyOrMissing(cJSON_GetObjectItemCaseSensitive(admin, "username")) &&
      emptyOrMissing(cJSON_GetObjectItemCaseSensitive(admin, "password"))) {
    c.keepAccounts = true;
    return {};
  }
  if (!copyString(cJSON_GetObjectItemCaseSensitive(admin, "username"), c.adminUsername, 1) ||
      !validUsername(c.adminUsername.data())) {
    return fail(SetupProblem::kAdminUsername, "username: 1 to 31 letters, digits, '.', '_' or '-'");
  }
  if (!copyString(cJSON_GetObjectItemCaseSensitive(admin, "password"), c.adminPassword, 0)) {
    return fail(SetupProblem::kAdminPassword, "password must have 12 to 64 characters");
  }
  const auto problem = checkPasswordPolicy(c.adminUsername.data(), c.adminPassword.data());
  if (problem != PasswordProblem::kNone) {
    return fail(SetupProblem::kAdminPassword, toString(problem));
  }
  return {};
}

SetupParse parseUnit(const cJSON* unit, SetupUnit& out) {
  const cJSON* port = cJSON_GetObjectItemCaseSensitive(unit, "port");
  if (!copyString(cJSON_GetObjectItemCaseSensitive(unit, "host"), out.host, 0) ||
      (out.host[0] != '\0' && !validHost(out.host.data()))) {
    return fail(SetupProblem::kUnitHost, "unit address must be an IPv4 address or host name");
  }
  if (port == nullptr) {
    out.port = 502;
    return {};
  }
  if (cJSON_IsNumber(port) == 0 || port->valuedouble < 1 || port->valuedouble > 65535 ||
      port->valuedouble != static_cast<double>(port->valueint)) {
    return fail(SetupProblem::kUnitPort, "unit port must be between 1 and 65535");
  }
  out.port = static_cast<uint16_t>(port->valueint);
  return {};
}

SetupParse parseUnits(const cJSON* units, SetupConfig& c) {
  if (cJSON_IsArray(units) == 0 || cJSON_GetArraySize(units) != static_cast<int>(kSetupUnitCount)) {
    return fail(SetupProblem::kNoUnit, "expected two unit entries");
  }
  bool any = false;
  for (std::size_t i = 0; i < kSetupUnitCount; ++i) {
    SetupParse r = parseUnit(cJSON_GetArrayItem(units, static_cast<int>(i)), c.units.at(i));
    if (!r.ok()) {
      return r;
    }
    any = any || c.units.at(i).host[0] != '\0';
  }
  if (!any) {
    return fail(SetupProblem::kNoUnit, "enter the address of at least one unit");
  }
  return {};
}

}  // namespace

SetupParse parseSetup(std::string_view json, bool accountsExist) {
  cJSON* root = cJSON_ParseWithLength(json.data(), json.size());
  if (root == nullptr) {
    return fail(SetupProblem::kBadJson, "expected a JSON object");
  }
  SetupConfig config;
  SetupParse r = parseWifi(cJSON_GetObjectItemCaseSensitive(root, "wifi"), config);
  if (r.ok()) {
    r = parseAdmin(cJSON_GetObjectItemCaseSensitive(root, "admin"), config, accountsExist);
  }
  if (r.ok()) {
    r = parseUnits(cJSON_GetObjectItemCaseSensitive(root, "units"), config);
  }
  cJSON_Delete(root);
  if (r.ok()) {
    r.config = config;  // partial secrets of rejected requests are not kept
  }
  return r;
}

SetupParse parseUnitSettings(std::string_view json) {
  cJSON* root = cJSON_ParseWithLength(json.data(), json.size());
  if (root == nullptr) {
    return fail(SetupProblem::kBadJson, "expected a JSON object");
  }
  SetupConfig config;
  SetupParse r = parseUnits(cJSON_GetObjectItemCaseSensitive(root, "units"), config);
  cJSON_Delete(root);
  if (r.ok()) {
    r.config = config;
  }
  return r;
}

bool SetupConfirmation::waiting(uint32_t nowS) const {
  return hasPending_ && !confirmed_ &&
         static_cast<int32_t>(nowS - submittedS_) < static_cast<int32_t>(kWindowS);
}

bool SetupConfirmation::submit(const SetupConfig& config, uint32_t nowS, uint32_t& remainingS) {
  if (confirmed_ || waiting(nowS)) {
    remainingS = confirmed_ ? 0 : kWindowS - (nowS - submittedS_);
    return false;
  }
  pending_ = config;
  hasPending_ = true;
  submittedS_ = nowS;
  remainingS = kWindowS;
  return true;
}

std::optional<SetupConfig> SetupConfirmation::confirm(uint32_t nowS) {
  if (!waiting(nowS)) {
    return std::nullopt;
  }
  confirmed_ = true;
  return pending_;
}

SetupConfirmation::Status SetupConfirmation::status(uint32_t nowS) const {
  Status s;
  if (hasPending_) {
    s.ssid = pending_.wifiSsid;
  }
  if (confirmed_) {
    s.state = State::kConfirmed;
  } else if (waiting(nowS)) {
    s.state = State::kWaiting;
    s.remainingS = kWindowS - (nowS - submittedS_);
  } else if (hasPending_) {
    s.state = State::kExpired;
  }
  return s;
}

const char* toString(SetupConfirmation::State state) {
  switch (state) {
    case SetupConfirmation::State::kIdle:
      return "idle";
    case SetupConfirmation::State::kWaiting:
      return "waiting";
    case SetupConfirmation::State::kConfirmed:
      return "confirmed";
    case SetupConfirmation::State::kExpired:
      return "expired";
  }
  return "unknown";
}

}  // namespace atrea::webapi
