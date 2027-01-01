// SPDX-License-Identifier: Apache-2.0
//
// Transport-independent REST API (docs/06-web-api-and-ui.md). The ESP32 HTTPS server adapts
// esp_http_server requests to Request/Response; tests call handle() directly.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "atrea/model/unit_state.hpp"
#include "atrea/webapi/auth.hpp"
#include "atrea/webapi/json.hpp"

namespace atrea::webapi {

enum class Method : uint8_t { kGet, kPost, kPut, kDelete, kOther };

struct Request {
  Method method = Method::kGet;
  std::string_view path;
  std::string_view cookieHeader;
  std::string_view requestedWith;  // X-Requested-With
  std::string_view body;
  uint32_t clientAddress = 0;  // IPv4, for brute-force protection
  uint32_t nowS = 0;           // monotonic seconds
};

struct Response {
  Response(char* buffer, std::size_t capacity) : body(buffer), capacity(capacity) {}
  int status = 200;
  const char* contentType = "application/json";
  std::array<char, 192> setCookie{};  // empty = no Set-Cookie header
  uint32_t retryAfterS = 0;           // > 0 adds a Retry-After header
  char* body;
  std::size_t capacity;
  std::size_t length = 0;
};

struct UnitView {
  uint8_t id = 0;  // 1-based
  const char* name = "";
  bool enabled = false;
  model::UnitState state;
  uint32_t nowMs = 0;  // same clock as state.link.lastOkMs
};

struct HealthView {
  const char* firmwareVersion = "";
  const char* idfVersion = "";
  uint32_t uptimeS = 0;
  uint32_t freeHeap = 0;
  uint32_t minFreeHeap = 0;
  int8_t rssi = 0;
  bool timeSynced = false;
};

class DataSource {
 public:
  DataSource() = default;
  virtual ~DataSource() = default;
  DataSource(const DataSource&) = delete;
  DataSource& operator=(const DataSource&) = delete;
  DataSource(DataSource&&) = delete;
  DataSource& operator=(DataSource&&) = delete;

  [[nodiscard]] virtual std::size_t unitCount() const = 0;
  [[nodiscard]] virtual UnitView unit(std::size_t index) const = 0;
  [[nodiscard]] virtual HealthView health() const = 0;
};

inline constexpr std::string_view kSessionCookie = "sid";
inline constexpr std::string_view kCsrfHeaderValue = "atrea-ui";
inline constexpr std::size_t kMaxBodySize = 8192;
inline constexpr std::size_t kMaxJsonDepth = 8;

/// Deepest nesting of arrays/objects in `json` (brackets inside strings ignored). cJSON parses
/// recursively; bodies deeper than kMaxJsonDepth are refused before parsing so a small request
/// can't exhaust the server task's stack.
[[nodiscard]] std::size_t jsonNestingDepth(std::string_view json);

class Api {
 public:
  Api(UserStore& users, SessionManager& sessions, LoginThrottle& throttle, const DataSource& data);

  void handle(const Request& request, Response& response);

  /// For the WebSocket handshake: the session behind a Cookie header, if valid.
  [[nodiscard]] std::optional<SessionInfo> authenticate(std::string_view cookieHeader,
                                                        uint32_t nowS);

  /// Writes {"type":"snapshot","units":[...]} for WebSocket clients.
  [[nodiscard]] std::size_t writeSnapshot(char* buffer, std::size_t capacity) const;

  /// Extracts a cookie value from a Cookie header ("a=1; sid=abc").
  [[nodiscard]] static std::string_view cookieValue(std::string_view header, std::string_view name);

 private:
  void login(const Request& req, Response& res);
  void logout(const Request& req, Response& res);
  void units(Response& res) const;
  void unit(std::size_t index, Response& res) const;
  void health(Response& res) const;

  UserStore* users_;
  SessionManager* sessions_;
  LoginThrottle* throttle_;
  const DataSource* data_;
};

/// Serializes one unit (shared by the REST API and WebSocket snapshots).
void writeUnit(JsonWriter& json, const UnitView& unit);

}  // namespace atrea::webapi
