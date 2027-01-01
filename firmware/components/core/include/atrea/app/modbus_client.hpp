// SPDX-License-Identifier: Apache-2.0
//
// Read-side Modbus client interface used by the monitor. Implemented by
// transport::ModbusTcpClient on the device and by fakes in tests.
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

}  // namespace atrea::app
