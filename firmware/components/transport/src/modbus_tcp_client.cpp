// SPDX-License-Identifier: Apache-2.0
#include "atrea/transport/modbus_tcp_client.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <charconv>
#include <cstring>
#include <ctime>

namespace atrea::transport {
namespace {

using modbus::Error;
using modbus::Expectation;
using modbus::FunctionCode;
using modbus::Response;

// CLOCK_MONOTONIC directly (POSIX on the host, esp_timer-based in ESP-IDF): deadlines must not
// move when SNTP sets the wall clock.
int64_t nowMs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

Response failure(Error error) {
  Response r;
  r.error = error;
  return r;
}

bool setNonBlocking(int fd, bool enable) {
  const int flags = fcntl(fd, F_GETFL, 0);  // NOLINT(cppcoreguidelines-pro-type-vararg)
  if (flags < 0) {
    return false;
  }
  const int updated =
      enable ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);  // NOLINT(hicpp-signed-bitwise)
  return fcntl(fd, F_SETFL, updated) == 0;  // NOLINT(cppcoreguidelines-pro-type-vararg)
}

// Waits until `fd` is ready for `events` or the deadline passes.
bool waitFor(int fd, int16_t events, int64_t deadlineMs) {
  for (;;) {
    const int64_t remaining = deadlineMs - nowMs();
    if (remaining <= 0) {
      return false;
    }
    pollfd p{fd, events, 0};
    const int rc = ::poll(&p, 1, static_cast<int>(remaining));
    if (rc > 0) {
      return true;
    }
    if (rc == 0 || errno != EINTR) {
      return false;
    }
  }
}

}  // namespace

ModbusTcpClient::ModbusTcpClient(const char* host, uint16_t port, ClientOptions options)
    : port_(port), options_(options) {
  std::strncpy(host_.data(), host, host_.size() - 1);
}

ModbusTcpClient::~ModbusTcpClient() { close(); }

void ModbusTcpClient::setTarget(const char* host, uint16_t port) {
  close();
  host_.fill('\0');
  std::strncpy(host_.data(), host, host_.size() - 1);
  port_ = port;
}

void ModbusTcpClient::close() {
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
}

bool ModbusTcpClient::connect() {
  close();
  addrinfo hints{};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* result = nullptr;
  std::array<char, 6> service{};  // "65535" + NUL
  (void)std::to_chars(service.data(), service.data() + service.size() - 1, port_);
  if (getaddrinfo(host_.data(), service.data(), &hints, &result) != 0 || result == nullptr) {
    return false;
  }
  const int fd = ::socket(result->ai_family, result->ai_socktype, result->ai_protocol);
  if (fd < 0) {
    freeaddrinfo(result);
    return false;
  }
  bool ok = setNonBlocking(fd, true);
  if (ok && ::connect(fd, result->ai_addr, result->ai_addrlen) != 0) {
    ok = errno == EINPROGRESS &&
         waitFor(fd, POLLOUT, nowMs() + static_cast<int64_t>(options_.connectTimeoutMs));
    int soError = 0;
    socklen_t len = sizeof(soError);
    ok = ok && getsockopt(fd, SOL_SOCKET, SO_ERROR, &soError, &len) == 0 && soError == 0;
  }
  freeaddrinfo(result);
  const int one = 1;
  ok = ok && setNonBlocking(fd, false) &&
       setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one)) == 0;
  if (!ok) {
    ::close(fd);
    return false;
  }
  fd_ = fd;
  return true;
}

bool ModbusTcpClient::sendAll(const uint8_t* data, std::size_t size) const {
  const int64_t deadline = nowMs() + static_cast<int64_t>(options_.responseTimeoutMs);
  std::size_t sent = 0;
  while (sent < size) {
    if (!waitFor(fd_, POLLOUT, deadline)) {
      return false;
    }
    const ssize_t n = ::send(fd_, data + sent, size - sent, 0);
    if (n <= 0) {
      if (n < 0 && errno == EINTR) {
        continue;
      }
      return false;
    }
    sent += static_cast<std::size_t>(n);
  }
  return true;
}

Error ModbusTcpClient::receiveExact(uint8_t* data, std::size_t size, int64_t deadlineMs) const {
  std::size_t received = 0;
  while (received < size) {
    if (!waitFor(fd_, POLLIN, deadlineMs)) {
      return Error::kTimeout;
    }
    const ssize_t n = ::recv(fd_, data + received, size - received, 0);
    if (n == 0) {
      return Error::kDisconnected;  // peer closed (e.g. RD5 with Modbus TCP disabled)
    }
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      return Error::kDisconnected;
    }
    received += static_cast<std::size_t>(n);
  }
  return Error::kNone;
}

Response ModbusTcpClient::transact(const Expectation& request, const modbus::Frame& frame) {
  if (frame.size == 0) {
    return failure(Error::kInvalidRequest);
  }
  if (!connected() && !connect()) {
    return failure(Error::kDisconnected);
  }
  if (!sendAll(frame.bytes.data(), frame.size)) {
    close();
    return failure(Error::kDisconnected);
  }
  const int64_t deadline = nowMs() + static_cast<int64_t>(options_.responseTimeoutMs);
  std::array<uint8_t, modbus::kMaxAduSize> adu{};
  Error error = receiveExact(adu.data(), modbus::kMbapSize, deadline);
  std::size_t pduLength = 0;
  if (error == Error::kNone) {
    uint16_t transactionId = 0;  // checked against the request in decodeResponse
    error = modbus::parseHeader(adu.data(), modbus::kMbapSize, transactionId, pduLength);
  }
  if (error == Error::kNone) {
    error = receiveExact(adu.data() + modbus::kMbapSize, pduLength, deadline);
  }
  if (error != Error::kNone) {
    close();
    return failure(error);
  }
  Response response = modbus::decodeResponse(request, adu.data(), modbus::kMbapSize + pduLength);
  if (!response.ok() && response.error != Error::kException) {
    close();  // out of sync: start clean on the next request
  }
  return response;
}

Response ModbusTcpClient::read(FunctionCode function, uint16_t address, uint16_t count) {
  const Expectation request{nextTransactionId_++, options_.unitId, function, address, count, 0};
  return transact(request, modbus::encodeRead(request));
}

Response ModbusTcpClient::writeSingleRegister(uint16_t address, uint16_t value) {
  const Expectation request{
      nextTransactionId_++, options_.unitId, FunctionCode::kWriteSingleRegister, address, 1, value};
  return transact(request, modbus::encodeWriteSingleRegister(request));
}

Response ModbusTcpClient::writeSingleCoil(uint16_t address, bool value) {
  const Expectation request{nextTransactionId_++,
                            options_.unitId,
                            FunctionCode::kWriteSingleCoil,
                            address,
                            1,
                            static_cast<uint16_t>(value ? 0xFF00U : 0U)};
  return transact(request, modbus::encodeWriteSingleCoil(request));
}

}  // namespace atrea::transport
