// SPDX-License-Identifier: Apache-2.0
#include "atrea/platform/web_server.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <optional>

#include "atrea/platform/auth_store.hpp"
#include "atrea/platform/state_store.hpp"
#include "atrea/platform/time_sync.hpp"
#include "atrea/platform/tls_identity.hpp"
#include "atrea/platform/wifi.hpp"
#include "atrea/webapi/api.hpp"
#include "esp_app_desc.h"
#include "esp_check.h"
#include "esp_http_server.h"
#include "esp_https_server.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "mdns.h"

namespace atrea::platform {
namespace {

constexpr const char* kTag = "web";
constexpr std::size_t kMaxWsClients = 3;
constexpr uint32_t kWsFullRefreshS = 15;

// ----- state shared by handlers (all run in the single HTTPS server task) -----------------------

uint32_t nowS() { return static_cast<uint32_t>(esp_timer_get_time() / 1000000); }
uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

class PlatformData final : public webapi::DataSource {
 public:
  explicit PlatformData(const DeviceConfig& config) {
    for (std::size_t i = 0; i < kUnitCount; ++i) {
      names_.at(i) = config.units.at(i).name;
    }
  }
  [[nodiscard]] std::size_t unitCount() const override { return kUnitCount; }
  [[nodiscard]] webapi::UnitView unit(std::size_t index) const override {
    const UnitSnapshot snap = snapshot(index);
    webapi::UnitView v;
    v.id = static_cast<uint8_t>(index + 1);
    v.name = names_.at(index).data();
    v.enabled = snap.enabled;
    v.state = snap.state;
    v.nowMs = nowMs();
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
            timeSynced()};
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
};

struct WsClient {
  int fd = -1;
  webapi::SessionToken token{};
};

struct Server {
  explicit Server(const DeviceConfig& config)
      : data(config), api(users, sessions, throttle, data) {}
  webapi::UserStore users;
  webapi::SessionManager sessions;
  webapi::LoginThrottle throttle;
  PlatformData data;
  webapi::Api api;
  TlsIdentity tls;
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

const char* statusLine(int status) {
  switch (status) {
    case 200:
      return "200 OK";
    case 204:
      return "204 No Content";
    case 400:
      return "400 Bad Request";
    case 401:
      return "401 Unauthorized";
    case 403:
      return "403 Forbidden";
    case 404:
      return "404 Not Found";
    case 405:
      return "405 Method Not Allowed";
    case 413:
      return "413 Content Too Large";
    case 429:
      return "429 Too Many Requests";
    default:
      return "500 Internal Server Error";
  }
}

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

  httpd_resp_set_status(req, statusLine(response.status));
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

// Placeholder until the PWA is embedded (next pull request).
esp_err_t staticHandler(httpd_req_t* req) {
  static constexpr char kPage[] =  // NOLINT(cppcoreguidelines-avoid-c-arrays)
      "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
      "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
      "<title>Atrea</title></head><body style=\"font-family:system-ui;margin:2rem\">"
      "<h1>Atrea controller</h1><p>The web app arrives with the next firmware update.</p>"
      "<p>API: <code>POST /api/auth/login</code>, then <code>/api/units</code> and "
      "<code>/api/health</code>.</p></body></html>";
  if (std::strcmp(req->uri, "/") != 0 && std::strcmp(req->uri, "/index.html") != 0) {
    httpd_resp_set_status(req, "404 Not Found");
    securityHeaders(req);
    return httpd_resp_send(req, "Not found", HTTPD_RESP_USE_STRLEN);
  }
  httpd_resp_set_type(req, "text/html; charset=utf-8");
  securityHeaders(req);
  return httpd_resp_send(req, kPage, sizeof(kPage) - 1);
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

esp_err_t startWebServer(const DeviceConfig& config) {
  static Server server(config);
  g_server = &server;
  if (loadAccounts(server.users) == 0) {
    ESP_LOGW(kTag, "no accounts exist: sign-in is impossible until one is created");
  }
  if (!loadOrCreateTlsIdentity(server.tls)) {
    return ESP_FAIL;
  }

  httpd_ssl_config_t conf = HTTPD_SSL_CONFIG_DEFAULT();
  conf.servercert = reinterpret_cast<const uint8_t*>(server.tls.certPem.data());  // NOLINT
  conf.servercert_len = std::strlen(server.tls.certPem.data()) + 1;
  conf.prvtkey_pem = reinterpret_cast<const uint8_t*>(server.tls.keyPem.data());  // NOLINT
  conf.prvtkey_len = std::strlen(server.tls.keyPem.data()) + 1;
  conf.httpd.max_open_sockets = 3;  // each TLS session costs RAM (no PSRAM)
  conf.httpd.lru_purge_enable = true;
  conf.httpd.stack_size = 10240;
  conf.httpd.max_uri_handlers = 8;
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

  startMdns();
  ESP_LOGI(kTag, "web server ready: https://atrea.local/ (certificate %s)",
           server.tls.fingerprint.data());
  return ESP_OK;
}

}  // namespace atrea::platform
