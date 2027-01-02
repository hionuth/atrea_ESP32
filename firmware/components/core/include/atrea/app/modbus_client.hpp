// SPDX-License-Identifier: Apache-2.0
//
// Modbus client interfaces used by the monitor. Implemented by transport::ModbusTcpClient on
// the device and by fakes in tests. Writes are called only from core/src/policy (ADR-0006,
// enforced by a Semgrep rule).
#pragma once

#include <cstdint>

#include "atrea/modbus/codec.hpp"

namespace atrea::app {

class ModbusReader {
 public:
  ModbusReader() = default;
  virtual ~ModbusReader() = default;
  ModbusReader(const ModbusReader&) = delete;
  ModbusReader& operator=(const ModbusReader&) = delete;
  ModbusReader(ModbusReader&&) = delete;
  ModbusReader& operator=(ModbusReader&&) = delete;

  /// Performs one read; connects first if needed. Never throws.
  [[nodiscard]] virtual modbus::Response read(modbus::FunctionCode function, uint16_t address,
                                              uint16_t count) = 0;
};

/// Reads and single writes (FC06 register, FC05 coil) over one connection.
class ModbusClient : public ModbusReader {
 public:
  [[nodiscard]] virtual modbus::Response writeSingleRegister(uint16_t address, uint16_t value) = 0;
  [[nodiscard]] virtual modbus::Response writeSingleCoil(uint16_t address, bool value) = 0;
};

}  // namespace atrea::app
