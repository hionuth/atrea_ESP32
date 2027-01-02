// SPDX-License-Identifier: Apache-2.0
//
// Transport-independent REST API (docs/06-web-api-and-ui.md). The ESP32 HTTPS server adapts
// esp_http_server requests to Request/Response; tests call handle() directly.
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "atrea/crypto/x509.hpp"
#include "atrea/model/unit_state.hpp"
#include "atrea/policy/audit_log.hpp"
#include "atrea/policy/control_job.hpp"
#include "atrea/policy/override_tracker.hpp"
#include "atrea/schedule/program.hpp"
#include "atrea/schedule/unit_scheduler.hpp"
#include "atrea/webapi/auth.hpp"
#include "atrea/webapi/json.hpp"
#include "atrea/webapi/setup.hpp"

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
  bool controlEnabled = false;  // the admin's "Allow control" setting (M4)
  const char* host = "";        // the unit's address, for the link to its own web interface
  std::array<uint32_t, 2> overrideRemainingS{};  // timed changes of power, mode (M5); 0 = none
  std::optional<int32_t> clockDriftS;            // unit clock minus local time (M5)
  bool controllerSchedule = false;               // Mode A runs this unit\'s programme (M6)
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
  const char* scheduleMode = "unit";  // who runs the weekly programme (M5): "unit" or "controller"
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

struct WifiNetwork {
  std::array<char, 33> ssid{};
  int8_t rssi = 0;
  bool open = false;
};

/// Platform side of first-time setup (ESP32: Wi-Fi scan, NVS, restart).
class SetupHandler {
 public:
  SetupHandler() = default;
  virtual ~SetupHandler() = default;
  SetupHandler(const SetupHandler&) = delete;
  SetupHandler& operator=(const SetupHandler&) = delete;
  SetupHandler(SetupHandler&&) = delete;
  SetupHandler& operator=(SetupHandler&&) = delete;

  /// Scans for Wi-Fi networks; writes up to `max` entries, strongest first. Returns the count.
  virtual std::size_t scan(WifiNetwork* out, std::size_t max) = 0;
  /// Holds a validated configuration until the button on the device confirms it (or the window
  /// ends). Returns false if another submission is already waiting; `remainingS` is its time left.
  virtual bool submit(const SetupConfig& config, uint32_t& remainingS) = 0;
  /// State of the pending submission, for the page to follow.
  [[nodiscard]] virtual SetupConfirmation::Status confirmation() = 0;
  /// The stored Wi-Fi network and unit addresses (Wi-Fi fallback only).
  [[nodiscard]] virtual SetupSaved saved() = 0;
};

/// Settings an admin can see and change (never the Wi-Fi password).
struct DeviceSettings {
  std::array<char, 33> wifiSsid{};  // read-only here: Wi-Fi changes go through setup
  std::array<SetupUnit, kSetupUnitCount> units{};
  std::array<char, 48> timezone{};  // POSIX TZ
  bool controlEnabled = false;      // "Allow control": writes to the units (M4), off by default
  // Who runs the weekly programme (ADR-0005): the units (Mode B, default) or this controller
  // (Mode A, M6).
  enum class ScheduleMode : uint8_t { kUnit = 0, kController = 1 };
  ScheduleMode scheduleMode = ScheduleMode::kUnit;
};

/// Platform side of the settings page (ESP32: NVS, restart). Called from the request task only.
class SettingsHandler {
 public:
  SettingsHandler() = default;
  virtual ~SettingsHandler() = default;
  SettingsHandler(const SettingsHandler&) = delete;
  SettingsHandler& operator=(const SettingsHandler&) = delete;
  SettingsHandler(SettingsHandler&&) = delete;
  SettingsHandler& operator=(SettingsHandler&&) = delete;

  /// Stores the accounts. The API changes its store only if this succeeds.
  [[nodiscard]] virtual bool saveAccounts(const UserStore& users) = 0;
  [[nodiscard]] virtual DeviceSettings current() = 0;
  /// Stores unit addresses and time zone (`wifiSsid` is ignored); they take effect after a
  /// restart a few seconds later.
  [[nodiscard]] virtual bool saveSettings(const DeviceSettings& settings) = 0;
};

/// Summary of the last crash's core dump (ESP-IDF esp_core_dump_summary_t, trimmed).
struct CrashSummary {
  std::array<char, 17> task{};  // task that crashed
  uint32_t pc = 0;
  std::array<uint32_t, 16> backtrace{};
  uint8_t depth = 0;
  bool corrupted = false;  // backtrace incomplete
  uint32_t sizeBytes = 0;  // of the core dump, for the download
};

struct DiagInfo {
  const char* resetReason = "";  // why the controller last started
  const char* partition = "";    // running app slot
  std::array<char, 17> build{};  // first 16 hex digits of the app's ELF SHA-256
  uint32_t largestFreeBlock = 0;
  uint32_t taskCount = 0;
  uint32_t ipv4 = 0;  // station address, host byte order; 0 = not connected
};

/// Platform side of the diagnostics page.
class DiagnosticsHandler {
 public:
  DiagnosticsHandler() = default;
  virtual ~DiagnosticsHandler() = default;
  DiagnosticsHandler(const DiagnosticsHandler&) = delete;
  DiagnosticsHandler& operator=(const DiagnosticsHandler&) = delete;
  DiagnosticsHandler(DiagnosticsHandler&&) = delete;
  DiagnosticsHandler& operator=(DiagnosticsHandler&&) = delete;

  [[nodiscard]] virtual DiagInfo info() = 0;
  [[nodiscard]] virtual std::optional<CrashSummary> crash() = 0;
  /// Erases the stored core dump. False if there is none.
  virtual bool eraseCrash() = 0;
  /// Copies the newest log lines (text) into `out`; returns the byte count.
  virtual std::size_t copyLogs(char* out, std::size_t capacity) = 0;
};

/// Platform side of the HTTPS certificate (ADR-0013). The private key stays on the device.
class TlsHandler {
 public:
  TlsHandler() = default;
  virtual ~TlsHandler() = default;
  TlsHandler(const TlsHandler&) = delete;
  TlsHandler& operator=(const TlsHandler&) = delete;
  TlsHandler(TlsHandler&&) = delete;
  TlsHandler& operator=(TlsHandler&&) = delete;

  /// The certificate in use.
  [[nodiscard]] virtual bool current(crypto::CertInfo& info) = 0;
  /// Writes a PEM certificate request for the device key; returns its length (0 on failure).
  virtual std::size_t csr(char* out, std::size_t capacity) = 0;
  /// Checks and stores a certificate; on success the controller restarts to use it.
  [[nodiscard]] virtual crypto::CertProblem install(std::string_view pem) = 0;
  /// Goes back to a self-signed certificate (same key); the controller restarts.
  [[nodiscard]] virtual bool restoreSelfSigned() = 0;
};

/// Platform side of unit control (M4): queues jobs for the unit tasks and keeps the audit log.
class ControlHandler {
 public:
  ControlHandler() = default;
  virtual ~ControlHandler() = default;
  ControlHandler(const ControlHandler&) = delete;
  ControlHandler& operator=(const ControlHandler&) = delete;
  ControlHandler(ControlHandler&&) = delete;
  ControlHandler& operator=(ControlHandler&&) = delete;

  enum class Submit : uint8_t { kQueued, kBusy };
  /// Hands a request (already checked against the latest state) to the unit's task.
  virtual Submit submit(std::size_t unitIndex, const policy::ControlRequest& request,
                        std::string_view user, uint32_t& jobId) = 0;
  /// A job's status while it is the unit's latest one.
  [[nodiscard]] virtual std::optional<policy::JobStatus> job(uint32_t id) = 0;
  /// Newest audit entries first; returns how many were written.
  virtual std::size_t audit(policy::AuditEntry* out, std::size_t max) = 0;
};

/// Platform side of Mode A (M6): the stored programmes and each unit's scheduler status.
class ScheduleHandler {
 public:
  ScheduleHandler() = default;
  virtual ~ScheduleHandler() = default;
  ScheduleHandler(const ScheduleHandler&) = delete;
  ScheduleHandler& operator=(const ScheduleHandler&) = delete;
  ScheduleHandler(ScheduleHandler&&) = delete;
  ScheduleHandler& operator=(ScheduleHandler&&) = delete;

  [[nodiscard]] virtual schedule::ScheduleConfig config() = 0;
  /// Stores the programmes; the schedulers apply the current switch point again. A unit whose
  /// programme is switched off in Mode A gets control handed back to its own schedule.
  [[nodiscard]] virtual bool save(const schedule::ScheduleConfig& config) = 0;
  [[nodiscard]] virtual schedule::UnitScheduler::Status status(std::size_t unit) = 0;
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

  /// Switches the API into setup mode: only the setup routes work. `accountsExist` marks the
  /// Wi-Fi fallback on a device that was set up before (admin fields become optional).
  /// Safe to call from another task than the one handling requests.
  void enableSetup(SetupHandler* handler, bool accountsExist = false) {
    accountsExist_.store(accountsExist);
    setup_.store(handler);
  }
  /// Enables the settings routes (users, unit addresses). Without a handler they answer 503.
  void setSettings(SettingsHandler* handler) { settings_ = handler; }
  /// Enables the diagnostics routes. Without a handler they answer 503.
  void setDiagnostics(DiagnosticsHandler* handler) { diagnostics_ = handler; }
  /// Enables the certificate routes. Without a handler they answer 503.
  void setTls(TlsHandler* handler) { tls_ = handler; }
  /// Enables the control routes (M4). Without a handler they answer 503.
  void setControl(ControlHandler* handler) { control_ = handler; }
  /// Enables the schedule routes (M6). Without a handler they answer 503.
  void setSchedule(ScheduleHandler* handler) { schedule_ = handler; }

  /// Leaves setup mode (the Wi-Fi fallback closes when the home network connects).
  void disableSetup() { setup_.store(nullptr); }
  [[nodiscard]] bool inSetupMode() const { return setup_.load() != nullptr; }

  /// For admin routes the server streams itself (firmware upload, crash dump download): normal
  /// mode, admin session, and the CSRF header on state-changing methods. Returns false and fills
  /// `response` with the problem otherwise. `request.body` is ignored.
  [[nodiscard]] bool authorizeAdminStream(const Request& request, Response& response);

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
  bool handleSetupMode(const Request& req, std::string_view path, Response& res);
  bool settingsRoute(const Request& req, std::string_view path, const SessionInfo& session,
                     Response& res);
  void usersRoutes(const Request& req, std::string_view path, const SessionInfo& session,
                   Response& res);
  void listUsers(Response& res) const;
  void addUser(const Request& req, Response& res);
  void deleteUser(std::string_view name, const SessionInfo& session, Response& res);
  void resetPassword(const Request& req, std::string_view name, const SessionInfo& session,
                     Response& res);
  void changeOwnPassword(const Request& req, const SessionInfo& session, Response& res);
  void configPathRoutes(const Request& req, std::string_view path, Response& res);
  void configRoutes(const Request& req, Response& res);
  void exportConfig(Response& res);
  void importConfig(const Request& req, Response& res);
  void applySettings(const std::array<SetupUnit, kSetupUnitCount>& units, std::string_view timezone,
                     Response& res, std::optional<bool> controlEnabled = std::nullopt,
                     std::optional<DeviceSettings::ScheduleMode> scheduleMode = std::nullopt);
  void diagRoutes(const Request& req, std::string_view path, Response& res);
  void tlsRoutes(const Request& req, std::string_view path, Response& res);
  bool controlRoute(const Request& req, std::string_view path, const SessionInfo& session,
                    Response& res);
  void submitControl(std::size_t unitIndex, const policy::ControlRequest& request,
                     const SessionInfo& session, Response& res);
  void jobRoute(std::string_view path, Response& res);
  void auditRoute(Response& res);
  void scheduleRoute(const Request& req, const SessionInfo& session, Response& res);
  /// Applies `change` to a copy of the accounts and keeps it only if it could be stored.
  template <typename Change>
  UserStore::Result commitUsers(Change change, Response& res);
  void setupRoutes(SetupHandler& setup, const Request& req, std::string_view path, Response& res);

  UserStore* users_;
  SessionManager* sessions_;
  LoginThrottle* throttle_;
  const DataSource* data_;
  std::atomic<SetupHandler*> setup_{nullptr};
  std::atomic<bool> accountsExist_{false};
  SettingsHandler* settings_ = nullptr;
  DiagnosticsHandler* diagnostics_ = nullptr;
  TlsHandler* tls_ = nullptr;
  ControlHandler* control_ = nullptr;
  ScheduleHandler* schedule_ = nullptr;
};

/// HTTP status line ("202 Accepted") for every status the API returns; nullptr for any other, so
/// the server can't silently turn an unmapped status into another one (found on the device:
/// 202 was sent as "500 Internal Server Error").
[[nodiscard]] const char* statusLine(int status);

/// RFC 9457 problem response, for handlers outside the API (firmware upload).
void problemResponse(Response& response, int status, std::string_view title,
                     std::string_view detail = {});

/// Serializes one unit (shared by the REST API and WebSocket snapshots).
void writeUnit(JsonWriter& json, const UnitView& unit);

}  // namespace atrea::webapi
