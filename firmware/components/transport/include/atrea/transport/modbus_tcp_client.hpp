// SPDX-License-Identifier: Apache-2.0
//
// Blocking Modbus TCP client for one unit, with connect/response timeouts.
// Any transport or framing error closes the connection so the next request starts clean;
// a Modbus exception response keeps it open. Not thread-safe: one task owns one client.
#pragma once

#include <array>
#include <cstdint>

#include "atrea/app/modbus_client.hpp"
#include "atrea/modbus/codec.hpp"

namespace atrea::transport {

struct ClientOptions {
  uint32_t connectTimeoutMs = 3000;
  uint32_t responseTimeoutMs = 2000;
  uint8_t unitId = 1;
};

class ModbusTcpClient final : public app::ModbusClient {
 public:
  ModbusTcpClient(const char* host, uint16_t port, ClientOptions options = {});
  ~ModbusTcpClient() override;
  ModbusTcpClient(const ModbusTcpClient&) = delete;
  ModbusTcpClient& operator=(const ModbusTcpClient&) = delete;
  ModbusTcpClient(ModbusTcpClient&&) = delete;
  ModbusTcpClient& operator=(ModbusTcpClient&&) = delete;

  [[nodiscard]] bool connect();
  void close();
  [[nodiscard]] bool connected() const { return fd_ >= 0; }

  [[nodiscard]] modbus::Response read(modbus::FunctionCode function, uint16_t address,
                                      uint16_t count) override;

  /// Changes the target (e.g. after a configuration change); closes any open connection.
  void setTarget(const char* host, uint16_t port);

  // Writes are only called by the write policy (ADR-0006, enforced by a Semgrep rule).
  [[nodiscard]] modbus::Response writeSingleRegister(uint16_t address, uint16_t value) override;
  [[nodiscard]] modbus::Response writeSingleCoil(uint16_t address, bool value) override;

 private:
  [[nodiscard]] modbus::Response transact(const modbus::Expectation& request,
                                          const modbus::Frame& frame);
  [[nodiscard]] bool sendAll(const uint8_t* data, std::size_t size) const;
  [[nodiscard]] modbus::Error receiveExact(uint8_t* data, std::size_t size,
                                           int64_t deadlineMs) const;

  std::array<char, 64> host_{};
  uint16_t port_;
  ClientOptions options_;
  int fd_ = -1;
  uint16_t nextTransactionId_ = 1;
};

}  // namespace atrea::transport
