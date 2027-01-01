// SPDX-License-Identifier: Apache-2.0
#include "atrea/modbus/codec.hpp"

namespace atrea::modbus {
namespace {

constexpr uint8_t kExceptionFlag = 0x80;

class Writer {
 public:
  explicit Writer(Frame& frame) : frame_(&frame) {}
  void u8(uint8_t v) { frame_->bytes.at(frame_->size++) = v; }
  void u16(uint16_t v) {
    u8(static_cast<uint8_t>(v >> 8U));
    u8(static_cast<uint8_t>(v & 0xFFU));
  }

 private:
  Frame* frame_;
};

uint16_t readU16(const uint8_t* p) {
  return static_cast<uint16_t>((static_cast<unsigned>(p[0]) << 8U) | p[1]);
}

// Writes the MBAP header for a PDU of `pduSize` bytes plus the function code.
void header(Writer& w, const Expectation& r, std::size_t pduSize) {
  w.u16(r.transactionId);
  w.u16(0);  // protocol id
  w.u16(static_cast<uint16_t>(pduSize + 1));
  w.u8(r.unitId);
  w.u8(static_cast<uint8_t>(r.function));
}

bool isRead(FunctionCode f) {
  return f == FunctionCode::kReadCoils || f == FunctionCode::kReadDiscreteInputs ||
         f == FunctionCode::kReadHoldingRegisters || f == FunctionCode::kReadInputRegisters;
}

bool isBitRead(FunctionCode f) {
  return f == FunctionCode::kReadCoils || f == FunctionCode::kReadDiscreteInputs;
}

// Read responses: byte count must match exactly what was requested.
void decodeRead(const Expectation& r, const uint8_t* pdu, std::size_t pduLength, Response& out) {
  const std::size_t expectedBytes =
      isBitRead(r.function) ? (r.count + 7U) / 8U : 2U * static_cast<std::size_t>(r.count);
  if (pduLength < 2 || pdu[1] != expectedBytes || pduLength != 2 + expectedBytes) {
    out.error = Error::kBadByteCount;
    return;
  }
  out.count = r.count;
  if (isBitRead(r.function)) {
    for (std::size_t i = 0; i < expectedBytes; ++i) {
      out.bits.at(i) = pdu[2 + i];
    }
    return;
  }
  for (std::size_t i = 0; i < r.count; ++i) {
    out.registers.at(i) = readU16(pdu + 2 + 2 * i);
  }
}

// Write responses: FC05/FC06 echo address and value, FC16 echoes address and count.
void decodeWriteEcho(const Expectation& r, const uint8_t* pdu, std::size_t pduLength,
                     Response& out) {
  if (pduLength != 5) {
    out.error = Error::kBadLength;
    return;
  }
  const bool multiple = r.function == FunctionCode::kWriteMultipleRegisters;
  const uint16_t expectedSecond = multiple ? r.count : r.value;
  if (readU16(pdu + 1) != r.address || readU16(pdu + 3) != expectedSecond) {
    out.error = Error::kEchoMismatch;
    return;
  }
  out.count = multiple ? r.count : 1;
}

// Header-level checks shared by every response; returns kNone if the PDU can be decoded.
Error checkEnvelope(const Expectation& r, const uint8_t* adu, std::size_t size,
                    std::size_t& pduLength) {
  uint16_t tid = 0;
  const Error error = parseHeader(adu, size, tid, pduLength);
  if (error != Error::kNone) {
    return error;
  }
  if (size != kMbapSize + pduLength) {
    return Error::kBadLength;
  }
  if (tid != r.transactionId) {
    return Error::kTransactionMismatch;
  }
  if (adu[6] != r.unitId) {
    return Error::kUnitMismatch;
  }
  return Error::kNone;
}

}  // namespace

const char* toString(Error error) {
  switch (error) {
    case Error::kNone:
      return "ok";
    case Error::kInvalidRequest:
      return "invalid request";
    case Error::kShortFrame:
      return "short frame";
    case Error::kBadProtocolId:
      return "bad protocol id";
    case Error::kBadLength:
      return "bad length";
    case Error::kTransactionMismatch:
      return "transaction id mismatch";
    case Error::kUnitMismatch:
      return "unit id mismatch";
    case Error::kFunctionMismatch:
      return "function code mismatch";
    case Error::kBadByteCount:
      return "bad byte count";
    case Error::kEchoMismatch:
      return "write echo mismatch";
    case Error::kException:
      return "modbus exception";
    case Error::kTimeout:
      return "timeout";
    case Error::kDisconnected:
      return "disconnected";
  }
  return "unknown";
}

Frame encodeRead(const Expectation& r) {
  Frame frame;
  const uint16_t max = isBitRead(r.function) ? kMaxReadBits : kMaxReadRegisters;
  if (!isRead(r.function) || r.count == 0 || r.count > max ||
      static_cast<uint32_t>(r.address) + r.count > 0x10000U) {
    return frame;
  }
  Writer w(frame);
  header(w, r, 5);
  w.u16(r.address);
  w.u16(r.count);
  return frame;
}

Frame encodeWriteSingleCoil(const Expectation& r) {
  Frame frame;
  if (r.function != FunctionCode::kWriteSingleCoil || (r.value != 0xFF00U && r.value != 0)) {
    return frame;
  }
  Writer w(frame);
  header(w, r, 5);
  w.u16(r.address);
  w.u16(r.value);
  return frame;
}

Frame encodeWriteSingleRegister(const Expectation& r) {
  Frame frame;
  if (r.function != FunctionCode::kWriteSingleRegister) {
    return frame;
  }
  Writer w(frame);
  header(w, r, 5);
  w.u16(r.address);
  w.u16(r.value);
  return frame;
}

Frame encodeWriteMultipleRegisters(const Expectation& r, const uint16_t* values) {
  Frame frame;
  if (r.function != FunctionCode::kWriteMultipleRegisters || values == nullptr || r.count == 0 ||
      r.count > kMaxWriteRegisters || static_cast<uint32_t>(r.address) + r.count > 0x10000U) {
    return frame;
  }
  Writer w(frame);
  header(w, r, 6U + 2U * r.count);
  w.u16(r.address);
  w.u16(r.count);
  w.u8(static_cast<uint8_t>(2U * r.count));
  for (uint16_t i = 0; i < r.count; ++i) {
    w.u16(values[i]);
  }
  return frame;
}

Error parseHeader(const uint8_t* h, std::size_t size, uint16_t& transactionId,
                  std::size_t& pduLength) {
  if (h == nullptr || size < kMbapSize) {
    return Error::kShortFrame;
  }
  if (readU16(h + 2) != 0) {
    return Error::kBadProtocolId;
  }
  const uint16_t length = readU16(h + 4);
  if (length < 2 || length > kMaxAduSize - 6) {
    return Error::kBadLength;
  }
  transactionId = readU16(h);
  pduLength = length - 1U;
  return Error::kNone;
}

bool Response::bit(std::size_t index) const {
  if (index >= count) {
    return false;
  }
  return ((bits.at(index / 8) >> (index % 8)) & 1U) != 0;
}

Response decodeResponse(const Expectation& r, const uint8_t* adu, std::size_t size) {
  Response out;
  std::size_t pduLength = 0;
  out.error = checkEnvelope(r, adu, size, pduLength);
  if (!out.ok()) {
    return out;
  }
  const uint8_t* pdu = adu + kMbapSize;
  const auto function = static_cast<uint8_t>(r.function);
  if (pdu[0] == (function | kExceptionFlag)) {
    out.error = pduLength == 2 ? Error::kException : Error::kBadLength;
    out.exceptionCode = pduLength == 2 ? pdu[1] : 0;
    return out;
  }
  if (pdu[0] != function) {
    out.error = Error::kFunctionMismatch;
    return out;
  }
  if (isRead(r.function)) {
    decodeRead(r, pdu, pduLength, out);
  } else {
    decodeWriteEcho(r, pdu, pduLength, out);
  }
  return out;
}

}  // namespace atrea::modbus
