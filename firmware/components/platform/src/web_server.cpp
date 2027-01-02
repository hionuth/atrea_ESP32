// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/web_server.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <ctime>
#include <optional>

#include "atrea/model/clock_drift.hpp"
#include "atrea/platform/auth_store.hpp"
#include "atrea/platform/config_store.hpp"
#include "atrea/platform/control_service.hpp"
#include "atrea/platform/diagnostics.hpp"
#include "atrea/platform/ota_update.hpp"
#include "atrea/platform/schedule_service.hpp"
#include "atrea/platform/state_store.hpp"
#include "atrea/platform/time_sync.hpp"
#include "atrea/platform/tls_identity.hpp"
#include "atrea/platform/unit_task.hpp"
#include "atrea/platform/wifi.hpp"
#include "atrea/webapi/api.hpp"
#include "atrea/webui/assets.hpp"
#include "esp_app_desc.h"
#include "esp_check.h"
#include "esp_http_server.h"
#include "esp_https_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lwip/sockets.h"
#include "mdns.h"
#include "sdkconfig.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "web";
constexpr std::size_t kMaxWsClients = 3;
constexpr uint32_t kWsFullRefreshS = 15;

// ----- state shared by handlers (all run in the single HTTPS server task) -----------------------

uint32_t nowS() { return static_cast<uint32_t>(esp_timer_get_time() / 1000000); }
uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

// Unit clock minus local time (M5), when both are known.
std::optional<int32_t> clockDrift(const model::UnitState& s, uint32_t nowMs) {
  const auto readAt = s.updatedAtMs.at(poll::index(poll::BatchId::kClock));
  if (!readAt || !timeSynced()) {
    return std::nullopt;
  }
  const std::time_t t = std::time(nullptr);
  std::tm local{};
  localtime_r(&t, &local);
  const model::Clock now{
      static_cast<uint16_t>(local.tm_year + 1900), static_cast<uint8_t>(local.tm_mon + 1),
      static_cast<uint8_t>(local.tm_mday),         static_cast<uint8_t>(local.tm_hour),
      static_cast<uint8_t>(local.tm_min),          static_cast<uint8_t>(local.tm_sec)};
  return model::clockDriftS(s.clock, (nowMs - *readAt) / 1000U, now);
}

class PlatformData final : public webapi::DataSource {
 public:
  explicit PlatformData(const DeviceConfig& config) {
    for (std::size_t i = 0; i < kUnitCount; ++i) {
      names_.at(i) = config.units.at(i).name;
      hosts_.at(i) = config.units.at(i).host;
    }
    scheduleMode_ = config.scheduleMode;
  }
  [[nodiscard]] std::size_t unitCount() const override { return kUnitCount; }
  [[nodiscard]] webapi::UnitView unit(std::size_t index) const override {
    const UnitSnapshot snap = snapshot(index);
    webapi::UnitView v;
    v.id = static_cast<uint8_t>(index + 1);
    v.name = names_.at(index).data();
    v.enabled = snap.enabled;
    v.controlEnabled = controlEnabled();
    v.host = hosts_.at(index).data();
    v.state = snap.state;
    v.nowMs = nowMs();
    for (std::size_t p = 0; p < v.overrideRemainingS.size(); ++p) {
      const uint32_t until = snap.overrideUntilMs.at(p);
      const auto left = static_cast<int32_t>(until - v.nowMs);
      v.overrideRemainingS.at(p) =
          until != 0 && left > 0 ? (static_cast<uint32_t>(left) + 999U) / 1000U : 0;
    }
    v.clockDriftS = clockDrift(snap.state, v.nowMs);
    v.controllerSchedule = controllerRunsUnit(index);
    return v;
  }
  [[nodiscard]] webapi::HealthView health() const override {
    const esp_app_desc_t* app = esp_app_get_description();
    return {app->version,
            app->idf_ver,
            nowS(),
            static_cast<uint32_t>(esp_get_free_heap_size()),
            static_cast<uint32_t>(esp_get_minimum_free_heap_size()),
            wifiRssi(),
            timeSynced(),
            scheduleMode_ == 1 ? "controller" : "unit"};
  }
  [[nodiscard]] uint32_t revisionSum() const {
    uint32_t sum = 0;
    for (std::size_t i = 0; i < kUnitCount; ++i) {
      sum += snapshot(i).revision;
    }
    return sum;
  }

 private:
  std::array<std::array<char, 32>, kUnitCount> names_{};
  std::array<std::array<char, 64>, kUnitCount> hosts_{};
  uint8_t scheduleMode_ = 0;
};

// Restarts in 3 s, after the current response has gone out.
void restartSoon() {
  const esp_timer_create_args_t args{[](void*) { restartDevice(); }, nullptr, ESP_TIMER_TASK,
                                     "restart", false};
  esp_timer_handle_t timer = nullptr;
  if (esp_timer_create(&args, &timer) == ESP_OK) {
    esp_timer_start_once(timer, 3'000'000);
  }
}

// Settings page: accounts and unit addresses in NVS. Runs in the HTTPS task only.
class PlatformSettings final : public webapi::SettingsHandler {
 public:
  bool saveAccounts(const webapi::UserStore& users) override {
    return platform::saveAccounts(users);
  }
  webapi::DeviceSettings current() override {
    const DeviceConfig config = loadConfig();
    webapi::DeviceSettings s;
    std::memcpy(s.wifiSsid.data(), config.wifiSsid.data(),
                std::min(s.wifiSsid.size(), config.wifiSsid.size()) - 1);
    for (std::size_t i = 0; i < kUnitCount && i < s.units.size(); ++i) {
      std::memcpy(s.units.at(i).host.data(), config.units.at(i).host.data(),
                  std::min(s.units.at(i).host.size(), config.units.at(i).host.size()) - 1);
      s.units.at(i).port = config.units.at(i).port;
    }
    std::memcpy(s.timezone.data(), config.timezone.data(),
                std::min(s.timezone.size(), config.timezone.size()) - 1);
    s.controlEnabled = config.controlEnabled;
    s.scheduleMode = config.scheduleMode == 1 ? webapi::DeviceSettings::ScheduleMode::kController
                                              : webapi::DeviceSettings::ScheduleMode::kUnit;
    return s;
  }
  bool saveSettings(const webapi::DeviceSettings& settings) override {
    DeviceConfig config = loadConfig();
    for (std::size_t i = 0; i < kUnitCount && i < settings.units.size(); ++i) {
      config.units.at(i).host.fill('\0');
      std::memcpy(config.units.at(i).host.data(), settings.units.at(i).host.data(),
                  std::min(config.units.at(i).host.size(), settings.units.at(i).host.size()) - 1);
      config.units.at(i).port = settings.units.at(i).port;
    }
    config.timezone.fill('\0');
    std::memcpy(config.timezone.data(), settings.timezone.data(),
                std::min(config.timezone.size(), settings.timezone.size()) - 1);
    if (settings.controlEnabled != config.controlEnabled) {
      ESP_LOGW(kTag, "control of the units %s by an admin",
               settings.controlEnabled ? "ENABLED" : "switched off");
    }
    config.controlEnabled = settings.controlEnabled;
    const uint8_t mode =
        settings.scheduleMode == webapi::DeviceSettings::ScheduleMode::kController ? 1 : 0;
    scheduleModeChanging(config.scheduleMode == 1, mode == 1);
    config.scheduleMode = mode;
    if (saveConfig(config) != ESP_OK) {
      return false;
    }
    ESP_LOGI(kTag, "settings changed; restarting in 3 s");
    restartSoon();  // the polling tasks and the clock start again with the new settings
    return true;
  }
};

// HTTPS certificate (ADR-0013): requests for the device key, certificates from the local CA.
class PlatformTls final : public webapi::TlsHandler {
 public:
  explicit PlatformTls(const TlsIdentity& id) : id_(&id) {}
  bool current(crypto::CertInfo& info) override {
    return crypto::describeCertificate(id_->certPem.data(), info);
  }
  std::size_t csr(char* out, std::size_t capacity) override {
    return crypto::writeCsr(id_->keyPem.data(), kTlsHost, wifiIpv4(), out, capacity);
  }
  crypto::CertProblem install(std::string_view pem) override {
    const crypto::CertProblem problem = installCertificate(*id_, pem);
    if (problem == crypto::CertProblem::kNone) {
      restartSoon();  // the HTTPS server loads the certificate at start
    }
    return problem;
  }
  bool restoreSelfSigned() override {
    const bool ok = restoreSelfSignedCertificate(*id_);
    if (ok) {
      restartSoon();
    }
    return ok;
  }

 private:
  const TlsIdentity* id_;
};

// First-time setup: scans Wi-Fi and holds a submission until the button confirms it; then stores
// the configuration and the admin, and restarts. The HTTPS task and the main task both use it.
class PlatformSetup final : public webapi::SetupHandler {
 public:
  explicit PlatformSetup(webapi::UserStore& users)
      : users_(&users), mutex_(xSemaphoreCreateMutex()) {}

  std::size_t scan(webapi::WifiNetwork* out, std::size_t max) override {
    return scanNetworks(out, max);
  }
  bool submit(const webapi::SetupConfig& c, uint32_t& remainingS) override {
    const Guard g(mutex_);
    const bool accepted = confirmation_.submit(c, nowS(), remainingS);
    if (accepted) {
      ESP_LOGI(kTag, "setup for Wi-Fi \"%s\" submitted: press the button within %u s",
               c.wifiSsid.data(), static_cast<unsigned>(remainingS));
    }
    return accepted;
  }
  webapi::SetupConfirmation::Status confirmation() override {
    const Guard g(mutex_);
    return confirmation_.status(nowS());
  }
  webapi::SetupSaved saved() override {
    const webapi::DeviceSettings current = PlatformSettings().current();
    webapi::SetupSaved s;
    s.wifiSsid = current.wifiSsid;
    s.units = current.units;
    return s;
  }
  bool awaiting() {
    const Guard g(mutex_);
    return confirmation_.status(nowS()).state == webapi::SetupConfirmation::State::kWaiting;
  }
  bool confirmAndApply() {
    std::optional<webapi::SetupConfig> c;
    {
      const Guard g(mutex_);
      c = confirmation_.confirm(nowS());
    }
    if (!c) {
      return false;
    }
    apply(*c);
    return true;
  }

 private:
  class Guard {
   public:
    explicit Guard(SemaphoreHandle_t m) : m_(m) { xSemaphoreTake(m_, portMAX_DELAY); }
    ~Guard() { xSemaphoreGive(m_); }
    Guard(const Guard&) = delete;
    Guard& operator=(const Guard&) = delete;
    Guard(Guard&&) = delete;
    Guard& operator=(Guard&&) = delete;

   private:
    SemaphoreHandle_t m_;
  };

  void apply(const webapi::SetupConfig& c) {
    DeviceConfig config = loadConfig();
    config.wifiSsid.fill('\0');
    std::memcpy(config.wifiSsid.data(), c.wifiSsid.data(), config.wifiSsid.size() - 1);
    config.wifiPassword.fill('\0');
    std::memcpy(config.wifiPassword.data(), c.wifiPassword.data(), config.wifiPassword.size() - 1);
    for (std::size_t i = 0; i < kUnitCount; ++i) {
      config.units.at(i).host.fill('\0');
      std::memcpy(config.units.at(i).host.data(), c.units.at(i).host.data(),
                  config.units.at(i).host.size() - 1);
      config.units.at(i).port = c.units.at(i).port;
    }
    if (!c.keepAccounts) {  // setup replaces any previous accounts
      webapi::UserStore fresh;
      if (fresh.add(c.adminUsername.data(), c.adminPassword.data(), webapi::Role::kAdmin,
                    CONFIG_ATREA_PBKDF2_ITERATIONS) != webapi::UserStore::Result::kOk ||
          !saveAccounts(fresh)) {
        ESP_LOGE(kTag, "setup could not save the admin account");
        return;
      }
      *users_ = fresh;
    }
    if (saveConfig(config) != ESP_OK) {
      ESP_LOGE(kTag, "setup could not save the configuration");
      return;
    }
    ESP_LOGI(kTag, "setup confirmed (Wi-Fi \"%s\", %s); restarting in 3 s", config.wifiSsid.data(),
             c.keepAccounts ? "accounts kept" : "new admin account");
    restartSoon();  // lets the page see "confirmed" first
  }

  webapi::UserStore* users_;
  SemaphoreHandle_t mutex_;
  webapi::SetupConfirmation confirmation_;
};

struct WsClient {
  int fd = -1;
  webapi::SessionToken token{};
};

struct Server {
  explicit Server(const DeviceConfig& config)
      : data(config), api(users, sessions, throttle, data), setup(users) {}
  webapi::UserStore users;
  webapi::SessionManager sessions;
  webapi::LoginThrottle throttle;
  PlatformData data;
  webapi::Api api;
  PlatformSetup setup;
  PlatformSettings settings;
  TlsIdentity tls;
  PlatformTls tlsHandler{tls};  // after tls, which it refers to
  httpd_handle_t https = nullptr;
  httpd_handle_t http = nullptr;
  std::array<WsClient, kMaxWsClients> wsClients{};
  uint32_t lastPushedRevision = UINT32_MAX;
  uint32_t lastPushS = 0;
  // Response and request buffers: only one request is handled at a time.
  std::array<char, 8192> responseBody{};
  std::array<char, webapi::kMaxBodySize + 1> requestBody{};
  std::array<char, 8192> wsBuffer{};
};

Server* g_server = nullptr;

// ----- helpers -------------------------------------------------------------------------------

void securityHeaders(httpd_req_t* req) {
  httpd_resp_set_hdr(req, "Content-Security-Policy",
                     "default-src 'self'; connect-src 'self'; frame-ancestors 'none'; "
                     "base-uri 'none'; form-action 'self'");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
  httpd_resp_set_hdr(req, "X-Frame-Options", "DENY");
}

// IPv4 address of the peer (IPv4-mapped IPv6 handled), 0 if unknown.
uint32_t clientAddress(httpd_req_t* req) {
  const int fd = httpd_req_to_sockfd(req);
  sockaddr_storage addr{};
  socklen_t len = sizeof(addr);
  if (getpeername(fd, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {  // NOLINT
    return 0;
  }
  if (addr.ss_family == AF_INET) {
    return reinterpret_cast<sockaddr_in*>(&addr)->sin_addr.s_addr;  // NOLINT
  }
  if (addr.ss_family == AF_INET6) {
    uint32_t v4 = 0;
    std::memcpy(&v4, &reinterpret_cast<sockaddr_in6*>(&addr)->sin6_addr.un.u32_addr[3],  // NOLINT
                sizeof(v4));
    return v4;
  }
  return 0;
}

template <std::size_t N>
std::string_view header(httpd_req_t* req, const char* name, std::array<char, N>& buf) {
  buf.fill('\0');
  if (httpd_req_get_hdr_value_str(req, name, buf.data(), buf.size()) != ESP_OK) {
    return {};
  }
  return buf.data();
}

webapi::Method method(const httpd_req_t* req) {
  switch (req->method) {
    case HTTP_GET:
      return webapi::Method::kGet;
    case HTTP_POST:
      return webapi::Method::kPost;
    case HTTP_PUT:
      return webapi::Method::kPut;
    case HTTP_DELETE:
      return webapi::Method::kDelete;
    default:
      return webapi::Method::kOther;
  }
}

// ----- handlers ------------------------------------------------------------------------------

esp_err_t sendResponse(httpd_req_t* req, const webapi::Response& response);

esp_err_t apiHandler(httpd_req_t* req) {
  Server& s = *g_server;
  std::array<char, 768> cookie{};
  std::array<char, 32> requestedWith{};
  webapi::Request request;
  request.method = method(req);
  request.path = req->uri;
  request.cookieHeader = header(req, "Cookie", cookie);
  request.requestedWith = header(req, "X-Requested-With", requestedWith);
  request.clientAddress = clientAddress(req);
  request.nowS = nowS();

  if (req->content_len > webapi::kMaxBodySize) {
    request.body = std::string_view(s.requestBody.data(), webapi::kMaxBodySize + 1);  // -> 413
  } else {
    std::size_t received = 0;
    while (received < req->content_len) {
      const int n =
          httpd_req_recv(req, s.requestBody.data() + received, req->content_len - received);
      if (n == HTTPD_SOCK_ERR_TIMEOUT) {
        continue;
      }
      if (n <= 0) {
        return ESP_FAIL;
      }
      received += static_cast<std::size_t>(n);
    }
    request.body = std::string_view(s.requestBody.data(), received);
  }

  webapi::Response response(s.responseBody.data(), s.responseBody.size());
  s.api.handle(request, response);
  return sendResponse(req, response);
}

esp_err_t sendResponse(httpd_req_t* req, const webapi::Response& response) {
  const char* status = webapi::statusLine(response.status);
  if (status == nullptr) {
    ESP_LOGE(kTag, "no status line for HTTP %d", response.status);
    status = "500 Internal Server Error";
  }
  httpd_resp_set_status(req, status);
  httpd_resp_set_type(req, response.contentType);
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  securityHeaders(req);
  if (response.setCookie[0] != '\0') {
    httpd_resp_set_hdr(req, "Set-Cookie", response.setCookie.data());
  }
  if (response.retryAfterS > 0) {
    static std::array<char, 12> retryAfter{};  // must outlive httpd_resp_send
    retryAfter.fill('\0');
    const auto r = std::to_chars(retryAfter.data(), retryAfter.data() + retryAfter.size() - 1,
                                 response.retryAfterS);
    (void)r;
    httpd_resp_set_hdr(req, "Retry-After", retryAfter.data());
  }
  return httpd_resp_send(req, response.body, static_cast<ssize_t>(response.length));
}

// Firmware upload (admin): streamed into the other app slot, then the device restarts into it.
esp_err_t otaHandler(httpd_req_t* req) {
  Server& s = *g_server;
  std::array<char, 768> cookie{};
  std::array<char, 32> requestedWith{};
  webapi::Request request;
  request.method = webapi::Method::kPost;
  request.path = req->uri;
  request.cookieHeader = header(req, "Cookie", cookie);
  request.requestedWith = header(req, "X-Requested-With", requestedWith);
  request.clientAddress = clientAddress(req);
  request.nowS = nowS();
  webapi::Response response(s.responseBody.data(), s.responseBody.size());
  if (!s.api.authorizeAdminStream(request, response)) {
    httpd_resp_set_hdr(req, "Connection", "close");  // don't read a large refused body
    return sendResponse(req, response);
  }
  std::array<char, 24> query{};
  std::array<char, 4> value{};
  const bool allowDowngrade =
      httpd_req_get_url_query_str(req, query.data(), query.size()) == ESP_OK &&
      httpd_query_key_value(query.data(), "allow_downgrade", value.data(), value.size()) ==
          ESP_OK &&
      std::strcmp(value.data(), "1") == 0;
  const OtaOutcome outcome = receiveFirmware(req, allowDowngrade);
  if (outcome.status != 200) {
    webapi::problemResponse(response, outcome.status, outcome.title, outcome.detail);
    return sendResponse(req, response);
  }
  webapi::JsonWriter json(response.body, response.capacity);
  json.beginObject().key("version").string(outcome.version.data());
  json.key("restart_in_s").number(3).endObject();
  response.length = json.size();
  const esp_err_t sent = sendResponse(req, response);
  restartSoon();  // closes the unit connections first
  return sent;
}

// Core dump of the last crash (admin), streamed from flash.
esp_err_t coreDumpHandler(httpd_req_t* req) {
  Server& s = *g_server;
  std::array<char, 768> cookie{};
  webapi::Request request;
  request.method = webapi::Method::kGet;
  request.path = req->uri;
  request.cookieHeader = header(req, "Cookie", cookie);
  request.clientAddress = clientAddress(req);
  request.nowS = nowS();
  webapi::Response response(s.responseBody.data(), s.responseBody.size());
  if (!s.api.authorizeAdminStream(request, response)) {
    return sendResponse(req, response);
  }
  securityHeaders(req);
  return sendCoreDump(req);
}

// The embedded web app (docs/06-web-api-and-ui.md#the-pwa). Hash routing: no server routes.
esp_err_t staticHandler(httpd_req_t* req) {
  securityHeaders(req);
  const webui::Asset* asset = webui::findAsset(req->uri);
  if (asset == nullptr) {
    httpd_resp_set_status(req, "404 Not Found");
    httpd_resp_set_type(req, "text/plain");
    return httpd_resp_send(req, "Not found", HTTPD_RESP_USE_STRLEN);
  }
  httpd_resp_set_type(req, asset->mimeType);
  if (asset->gzipped) {
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
  }
  httpd_resp_set_hdr(req, "Cache-Control",
                     asset->immutable ? "public, max-age=31536000, immutable" : "no-cache");
  return httpd_resp_send(req, reinterpret_cast<const char*>(asset->data),  // NOLINT
                         static_cast<ssize_t>(asset->size));
}

void pushSnapshot(bool force);
void pushForcedWork(void* /*arg*/) { pushSnapshot(true); }

// Before the upgrade: only clients with a valid session may open a WebSocket.
esp_err_t wsPreHandshake(httpd_req_t* req) {
  std::array<char, 768> cookie{};
  if (!g_server->api.authenticate(header(req, "Cookie", cookie), nowS())) {
    ESP_LOGW(kTag, "WebSocket without a valid session refused");
    return ESP_FAIL;
  }
  return ESP_OK;
}

// After the upgrade: remember the client and its session, then send it a snapshot.
esp_err_t wsPostHandshake(httpd_req_t* req) {
  Server& s = *g_server;
  std::array<char, 768> cookie{};
  const std::string_view token =
      webapi::Api::cookieValue(header(req, "Cookie", cookie), webapi::kSessionCookie);
  auto* slot = std::find_if(s.wsClients.begin(), s.wsClients.end(),
                            [](const WsClient& c) { return c.fd < 0; });
  if (slot == s.wsClients.end()) {
    ESP_LOGW(kTag, "too many WebSocket clients");
    return ESP_FAIL;
  }
  slot->fd = httpd_req_to_sockfd(req);
  slot->token.fill('\0');
  std::memcpy(slot->token.data(), token.data(), std::min(token.size(), slot->token.size() - 1));
  return httpd_queue_work(s.https, pushForcedWork, nullptr);
}

// Frames from the client (e.g. {"type":"ping"}): read and discard; control frames are automatic.
esp_err_t wsHandler(httpd_req_t* req) {
  httpd_ws_frame_t frame{};
  if (httpd_ws_recv_frame(req, &frame, 0) != ESP_OK) {
    return ESP_FAIL;
  }
  if (frame.len > 0 && frame.len < 256) {
    std::array<uint8_t, 256> payload{};
    frame.payload = payload.data();
    return httpd_ws_recv_frame(req, &frame, frame.len);
  }
  return frame.len == 0 ? ESP_OK : ESP_FAIL;
}

void pushSnapshot(bool force) {
  Server& s = *g_server;
  const uint32_t revision = s.data.revisionSum();
  const uint32_t now = nowS();
  if (!force && revision == s.lastPushedRevision && now - s.lastPushS < kWsFullRefreshS) {
    return;
  }
  std::size_t length = 0;
  for (auto& c : s.wsClients) {
    if (c.fd < 0) {
      continue;
    }
    const bool stillWs = httpd_ws_get_fd_info(s.https, c.fd) == HTTPD_WS_CLIENT_WEBSOCKET;
    std::array<char, 80> cookie{};
    std::memcpy(cookie.data(), "sid=", 4);
    std::memcpy(cookie.data() + 4, c.token.data(), webapi::kSessionTokenHexLength);
    if (!stillWs || !s.api.authenticate(cookie.data(), now)) {
      if (stillWs) {
        httpd_sess_trigger_close(s.https, c.fd);  // session expired or revoked
      }
      c.fd = -1;
      continue;
    }
    if (length == 0) {
      length = s.api.writeSnapshot(s.wsBuffer.data(), s.wsBuffer.size());
      if (length == 0) {
        return;
      }
    }
    httpd_ws_frame_t frame{};
    frame.type = HTTPD_WS_TYPE_TEXT;
    frame.payload = reinterpret_cast<uint8_t*>(s.wsBuffer.data());  // NOLINT
    frame.len = length;
    if (httpd_ws_send_frame_async(s.https, c.fd, &frame) != ESP_OK) {
      c.fd = -1;
    }
  }
  s.lastPushedRevision = revision;
  s.lastPushS = now;
}

void pushWork(void* /*arg*/) { pushSnapshot(false); }

void pushTimer(void* /*arg*/) {
  if (g_server != nullptr && g_server->https != nullptr) {
    httpd_queue_work(g_server->https, pushWork, nullptr);
  }
}

esp_err_t redirectHandler(httpd_req_t* req) {
  // Redirect to our own address rather than the Host header (no open redirect).
  static std::array<char, 48> location{};
  esp_netif_ip_info_t ip{};
  esp_netif_get_ip_info(esp_netif_get_handle_from_ifkey("WIFI_STA_DEF"), &ip);
  if (ip.ip.addr == 0) {  // setup mode: the access point's address
    esp_netif_get_ip_info(esp_netif_get_handle_from_ifkey("WIFI_AP_DEF"), &ip);
  }
  location.fill('\0');
  std::strncpy(location.data(), "https://", location.size() - 1);
  esp_ip4addr_ntoa(&ip.ip, location.data() + 8, static_cast<int>(location.size() - 9));
  std::strncat(location.data(), "/", location.size() - std::strlen(location.data()) - 1);
  httpd_resp_set_status(req, "301 Moved Permanently");
  httpd_resp_set_hdr(req, "Location", location.data());
  return httpd_resp_send(req, nullptr, 0);
}

void startMdns() {
  if (mdns_init() != ESP_OK) {
    ESP_LOGW(kTag, "mDNS failed to start");
    return;
  }
  mdns_hostname_set("atrea");
  mdns_instance_name_set("Atrea controller");
  mdns_service_add(nullptr, "_https", "_tcp", 443, nullptr, 0);
}

}  // namespace

esp_err_t initWebServer(const DeviceConfig& config) {
  static Server server(config);
  g_server = &server;
  loadAccounts(server.users);
  server.api.setSettings(&server.settings);
  server.api.setDiagnostics(&diagnostics());
  server.api.setTls(&server.tlsHandler);
  server.api.setControl(&controlHandler());
  server.api.setSchedule(&scheduleHandler());
  return loadOrCreateTlsIdentity(server.tls) ? ESP_OK : ESP_FAIL;
}

bool webServerRunning() { return g_server != nullptr && g_server->https != nullptr; }

bool webHasAccounts() { return g_server != nullptr && !g_server->users.empty(); }

void openSetupFallback() {
  if (g_server != nullptr) {
    g_server->api.enableSetup(&g_server->setup, !g_server->users.empty());
  }
}

void closeSetupFallback() {
  if (g_server != nullptr) {
    g_server->api.disableSetup();
  }
}

bool setupAwaitingButton() { return g_server != nullptr && g_server->setup.awaiting(); }

bool confirmSetupByButton() { return g_server != nullptr && g_server->setup.confirmAndApply(); }

esp_err_t startWebServer(bool setupMode) {
  if (g_server == nullptr) {
    return ESP_ERR_INVALID_STATE;
  }
  Server& server = *g_server;
  if (setupMode) {
    server.api.enableSetup(&server.setup);
  }
  httpd_ssl_config_t conf = HTTPD_SSL_CONFIG_DEFAULT();
  conf.servercert = reinterpret_cast<const uint8_t*>(server.tls.certPem.data());  // NOLINT
  conf.servercert_len = std::strlen(server.tls.certPem.data()) + 1;
  conf.prvtkey_pem = reinterpret_cast<const uint8_t*>(server.tls.keyPem.data());  // NOLINT
  conf.prvtkey_len = std::strlen(server.tls.keyPem.data()) + 1;
  conf.httpd.max_open_sockets = 3;  // each TLS session costs RAM (no PSRAM)
  conf.httpd.lru_purge_enable = true;
  conf.httpd.stack_size = 10240;
  conf.httpd.max_uri_handlers = 12;
  conf.httpd.uri_match_fn = httpd_uri_match_wildcard;
  ESP_RETURN_ON_ERROR(httpd_ssl_start(&server.https, &conf), kTag, "HTTPS server failed");

  httpd_uri_t ws{};
  ws.uri = "/api/ws";
  ws.method = HTTP_GET;
  ws.handler = wsHandler;
  ws.is_websocket = true;
  ws.ws_pre_handshake_cb = wsPreHandshake;
  ws.ws_post_handshake_cb = wsPostHandshake;
  httpd_register_uri_handler(server.https, &ws);
  httpd_uri_t ota{};  // before the /api/* handlers, which would match it too
  ota.uri = "/api/ota";
  ota.method = HTTP_POST;
  ota.handler = otaHandler;
  httpd_register_uri_handler(server.https, &ota);
  httpd_uri_t coredump{};
  coredump.uri = "/api/diag/coredump";
  coredump.method = HTTP_GET;
  coredump.handler = coreDumpHandler;
  httpd_register_uri_handler(server.https, &coredump);
  for (httpd_method_t m : {HTTP_GET, HTTP_POST, HTTP_PUT, HTTP_DELETE}) {
    httpd_uri_t api{};
    api.uri = "/api/*";
    api.method = m;
    api.handler = apiHandler;
    httpd_register_uri_handler(server.https, &api);
  }
  httpd_uri_t page{};
  page.uri = "/*";
  page.method = HTTP_GET;
  page.handler = staticHandler;
  httpd_register_uri_handler(server.https, &page);

  httpd_config_t plain = HTTPD_DEFAULT_CONFIG();
  plain.server_port = 80;
  plain.ctrl_port = conf.httpd.ctrl_port + 1;
  plain.max_open_sockets = 2;
  plain.uri_match_fn = httpd_uri_match_wildcard;
  if (httpd_start(&server.http, &plain) == ESP_OK) {
    httpd_uri_t redirect{};
    redirect.uri = "/*";
    redirect.method = HTTP_GET;
    redirect.handler = redirectHandler;
    httpd_register_uri_handler(server.http, &redirect);
  }

  const esp_timer_create_args_t timerArgs{pushTimer, nullptr, ESP_TIMER_TASK, "ws_push", false};
  esp_timer_handle_t timer = nullptr;
  ESP_RETURN_ON_ERROR(esp_timer_create(&timerArgs, &timer), kTag, "timer");
  ESP_RETURN_ON_ERROR(esp_timer_start_periodic(timer, 1000 * 1000), kTag, "timer");

  if (!setupMode) {
    startMdns();
  }
  ESP_LOGI(kTag, "web server ready: %s (certificate %s)%s",
           setupMode ? "https://192.168.4.1/" : "https://atrea.local/",
           server.tls.fingerprint.data(),
           webui::isPlaceholder() ? " [web app not embedded: placeholder page]" : "");
  return ESP_OK;
}

}  // namespace atrea::platform
