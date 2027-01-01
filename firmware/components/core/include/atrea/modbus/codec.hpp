// SPDX-License-Identifier: Apache-2.0
//
// Modbus TCP client-side codec (ADR-0003): request encoding and strict response
// validation. Pure functions, fixed-size buffers, no allocation, no exceptions.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace atrea::modbus {

enum class FunctionCode : uint8_t {
  kReadCoils = 0x01,
  kReadDiscreteInputs = 0x02,
  kReadHoldingRegisters = 0x03,
  kReadInputRegisters = 0x04,
  kWriteSingleCoil = 0x05,
  kWriteSingleRegister = 0x06,
  kWriteMultipleRegisters = 0x10,
};

enum class Error : uint8_t {
  kNone,
  kInvalidRequest,       // count or arguments outside what the protocol allows
  kShortFrame,           // fewer bytes than the header or PDU needs
  kBadProtocolId,        // MBAP protocol id is not 0
  kBadLength,            // MBAP length disagrees with the received bytes
  kTransactionMismatch,  // response for a different request
  kUnitMismatch,
  kFunctionMismatch,
  kBadByteCount,  // read response byte count disagrees with the requested count
  kEchoMismatch,  // write response does not echo the request
  kException,     // the server answered with a Modbus exception (see exceptionCode)
  kTimeout,       // transport: no (complete) response in time
  kDisconnected,  // transport: not connected, connect failed, or peer closed
};

[[nodiscard]] const char* toString(Error error);

inline constexpr std::size_t kMbapSize = 7;
inline constexpr std::size_t kMaxAduSize = 260;
inline constexpr uint16_t kMaxReadRegisters = 125;
inline constexpr uint16_t kMaxReadBits = 2000;
inline constexpr uint16_t kMaxWriteRegisters = 123;

/// An encoded request ADU. `size == 0` means the request was invalid.
struct Frame {
  std::array<uint8_t, kMaxAduSize> bytes{};
  std::size_t size = 0;
};

/// What the client asked for; used to validate the matching response.
struct Expectation {
  uint16_t transactionId = 0;
  uint8_t unitId = 0;
  FunctionCode function = FunctionCode::kReadHoldingRegisters;
  uint16_t address = 0;
  uint16_t count = 0;  // registers or bits to read, registers written (FC16), 1 otherwise
  uint16_t value = 0;  // single-write value (FC05 as 0xFF00/0x0000, FC06 register value)
};

[[nodiscard]] Frame encodeRead(const Expectation& request);
[[nodiscard]] Frame encodeWriteSingleCoil(const Expectation& request);
[[nodiscard]] Frame encodeWriteSingleRegister(const Expectation& request);
[[nodiscard]] Frame encodeWriteMultipleRegisters(const Expectation& request,
                                                 const uint16_t* values);

/// Parses the 7-byte MBAP header; on success `pduLength` is the number of bytes to read next.
[[nodiscard]] Error parseHeader(const uint8_t* header, std::size_t size, uint16_t& transactionId,
                                std::size_t& pduLength);

struct Response {
  Error error = Error::kNone;
  uint8_t exceptionCode = 0;
  uint16_t count = 0;
  std::array<uint16_t, kMaxReadRegisters> registers{};
  std::array<uint8_t, (kMaxReadBits + 7) / 8> bits{};

  [[nodiscard]] bool ok() const { return error == Error::kNone; }
  [[nodiscard]] bool bit(std::size_t index) const;
};

/// Validates a complete response ADU against the request it answers.
[[nodiscard]] Response decodeResponse(const Expectation& request, const uint8_t* adu,
                                      std::size_t size);

}  // namespace atrea::modbus
