// SPDX-License-Identifier: Apache-2.0
#include "atrea/modbus/codec.hpp"

#include <gtest/gtest.h>

#include <vector>

namespace atrea::modbus {
namespace {

std::vector<uint8_t> bytes(const Frame& f) {
  return {f.bytes.begin(), f.bytes.begin() + static_cast<std::ptrdiff_t>(f.size)};
}

Expectation readHolding(uint16_t tid, uint16_t address, uint16_t count) {
  return {tid, 1, FunctionCode::kReadHoldingRegisters, address, count, 0};
}

Response decode(const Expectation& r, std::vector<uint8_t> adu) {
  return decodeResponse(r, adu.data(), adu.size());
}

TEST(Encode, ReadHoldingRegisters) {
  // FC03 H10700 x8 -> 0x29CC
  EXPECT_EQ(bytes(encodeRead(readHolding(0x0102, 10700, 8))),
            (std::vector<uint8_t>{0x01, 0x02, 0, 0, 0, 6, 1, 0x03, 0x29, 0xCC, 0, 8}));
}

TEST(Encode, RejectsInvalidReads) {
  EXPECT_EQ(encodeRead(readHolding(1, 10700, 0)).size, 0U);
  EXPECT_EQ(encodeRead(readHolding(1, 10700, 126)).size, 0U);
  EXPECT_EQ(encodeRead(readHolding(1, 0xFFFF, 2)).size, 0U);  // runs past 65535
  EXPECT_EQ(encodeRead({1, 1, FunctionCode::kReadCoils, 0, 2001, 0}).size, 0U);
  EXPECT_EQ(encodeRead({1, 1, FunctionCode::kWriteSingleRegister, 0, 1, 0}).size, 0U);
}

TEST(Encode, Writes) {
  EXPECT_EQ(
      bytes(encodeWriteSingleRegister({7, 1, FunctionCode::kWriteSingleRegister, 10708, 1, 60})),
      (std::vector<uint8_t>{0, 7, 0, 0, 0, 6, 1, 0x06, 0x29, 0xD4, 0, 60}));
  EXPECT_EQ(bytes(encodeWriteSingleCoil({8, 1, FunctionCode::kWriteSingleCoil, 10007, 1, 0xFF00})),
            (std::vector<uint8_t>{0, 8, 0, 0, 0, 6, 1, 0x05, 0x27, 0x17, 0xFF, 0}));
  EXPECT_EQ(encodeWriteSingleCoil({8, 1, FunctionCode::kWriteSingleCoil, 10007, 1, 1}).size, 0U);
  const uint16_t values[] = {0, 0};  // NOLINT(cppcoreguidelines-avoid-c-arrays)
  EXPECT_EQ(bytes(encodeWriteMultipleRegisters(
                {9, 1, FunctionCode::kWriteMultipleRegisters, 10700, 2, 0}, values)),
            (std::vector<uint8_t>{0, 9, 0, 0, 0, 11, 1, 0x10, 0x29, 0xCC, 0, 2, 4, 0, 0, 0, 0}));
}

TEST(Decode, HoldingRegisters) {
  const auto r = decode(readHolding(5, 10704, 2), {0, 5, 0, 0, 0, 7, 1, 3, 4, 0, 35, 0, 2});
  ASSERT_TRUE(r.ok());
  EXPECT_EQ(r.count, 2);
  EXPECT_EQ(r.registers[0], 35);
  EXPECT_EQ(r.registers[1], 2);
}

TEST(Decode, DiscreteInputs) {
  const Expectation req{3, 1, FunctionCode::kReadDiscreteInputs, 11100, 10, 0};
  const auto r = decode(req, {0, 3, 0, 0, 0, 5, 1, 2, 2, 0x00, 0x02});
  ASSERT_TRUE(r.ok());
  EXPECT_FALSE(r.bit(0));
  EXPECT_TRUE(r.bit(9));
  EXPECT_FALSE(r.bit(10));  // beyond count
}

TEST(Decode, ExceptionResponse) {
  const auto r = decode(readHolding(5, 10510, 1), {0, 5, 0, 0, 0, 3, 1, 0x83, 0x02});
  EXPECT_EQ(r.error, Error::kException);
  EXPECT_EQ(r.exceptionCode, 2);
}

TEST(Decode, WriteEcho) {
  const Expectation req{7, 1, FunctionCode::kWriteSingleRegister, 10708, 1, 60};
  EXPECT_TRUE(decode(req, {0, 7, 0, 0, 0, 6, 1, 6, 0x29, 0xD4, 0, 60}).ok());
  EXPECT_EQ(decode(req, {0, 7, 0, 0, 0, 6, 1, 6, 0x29, 0xD4, 0, 61}).error, Error::kEchoMismatch);
}

struct BadCase {
  const char* name;
  std::vector<uint8_t> adu;
  Error expected;
};

class DecodeRejects : public ::testing::TestWithParam<BadCase> {};

TEST_P(DecodeRejects, Frame) {
  EXPECT_EQ(decode(readHolding(5, 10704, 1), GetParam().adu).error, GetParam().expected);
}

INSTANTIATE_TEST_SUITE_P(
    Codec, DecodeRejects,
    ::testing::Values(
        BadCase{"short", {0, 5, 0, 0}, Error::kShortFrame},
        BadCase{"protocol", {0, 5, 0, 1, 0, 5, 1, 3, 2, 0, 35}, Error::kBadProtocolId},
        BadCase{"length", {0, 5, 0, 0, 0, 9, 1, 3, 2, 0, 35}, Error::kBadLength},
        BadCase{"tid", {0, 6, 0, 0, 0, 5, 1, 3, 2, 0, 35}, Error::kTransactionMismatch},
        BadCase{"unit", {0, 5, 0, 0, 0, 5, 2, 3, 2, 0, 35}, Error::kUnitMismatch},
        BadCase{"function", {0, 5, 0, 0, 0, 5, 1, 4, 2, 0, 35}, Error::kFunctionMismatch},
        BadCase{"bytecount", {0, 5, 0, 0, 0, 5, 1, 3, 4, 0, 35}, Error::kBadByteCount},
        BadCase{"truncated", {0, 5, 0, 0, 0, 4, 1, 3, 2, 0}, Error::kBadByteCount},
        BadCase{"exc-len", {0, 5, 0, 0, 0, 4, 1, 0x83, 2, 0}, Error::kBadLength}),
    [](const auto& info) {
      return std::string(info.param.name) == "exc-len" ? std::string("excLen")
                                                       : std::string(info.param.name);
    });

TEST(Errors, AllHaveNames) {
  for (auto e : {Error::kNone, Error::kInvalidRequest, Error::kShortFrame, Error::kBadProtocolId,
                 Error::kBadLength, Error::kTransactionMismatch, Error::kUnitMismatch,
                 Error::kFunctionMismatch, Error::kBadByteCount, Error::kEchoMismatch,
                 Error::kException, Error::kTimeout, Error::kDisconnected}) {
    EXPECT_STRNE(toString(e), "unknown");
  }
}

TEST(Encode, RejectsWrongFunctionForWriteEncoders) {
  const uint16_t values[] = {1};  // NOLINT(cppcoreguidelines-avoid-c-arrays)
  EXPECT_EQ(encodeWriteSingleRegister({1, 1, FunctionCode::kReadCoils, 0, 1, 0}).size, 0U);
  EXPECT_EQ(
      encodeWriteMultipleRegisters({1, 1, FunctionCode::kWriteMultipleRegisters, 0, 0, 0}, values)
          .size,
      0U);
  EXPECT_EQ(
      encodeWriteMultipleRegisters({1, 1, FunctionCode::kWriteMultipleRegisters, 0, 1, 0}, nullptr)
          .size,
      0U);
}

TEST(Decode, MultipleRegisterWriteEcho) {
  const Expectation req{9, 1, FunctionCode::kWriteMultipleRegisters, 10700, 2, 0};
  const auto ok = decode(req, {0, 9, 0, 0, 0, 6, 1, 0x10, 0x29, 0xCC, 0, 2});
  EXPECT_TRUE(ok.ok());
  EXPECT_EQ(ok.count, 2);
  EXPECT_EQ(decode(req, {0, 9, 0, 0, 0, 6, 1, 0x10, 0x29, 0xCC, 0, 3}).error, Error::kEchoMismatch);
  EXPECT_EQ(decode(req, {0, 9, 0, 0, 0, 5, 1, 0x10, 0x29, 0xCC, 0}).error, Error::kBadLength);
}

TEST(Decode, NeverReadsPastTheBuffer) {
  // Every prefix of a valid frame must be rejected without reading out of bounds (ASan checks).
  const std::vector<uint8_t> valid{0, 5, 0, 0, 0, 5, 1, 3, 2, 0, 35};
  for (std::size_t n = 0; n < valid.size(); ++n) {
    std::vector<uint8_t> prefix(valid.begin(), valid.begin() + static_cast<std::ptrdiff_t>(n));
    EXPECT_FALSE(decode(readHolding(5, 10704, 1), prefix).ok()) << n;
  }
  EXPECT_TRUE(decode(readHolding(5, 10704, 1), valid).ok());
}

}  // namespace
}  // namespace atrea::modbus
