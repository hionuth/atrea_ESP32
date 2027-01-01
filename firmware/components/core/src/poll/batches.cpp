// SPDX-License-Identifier: Apache-2.0
#include "atrea/poll/batches.hpp"

namespace atrea::poll {
namespace {

using modbus::FunctionCode;

constexpr uint32_t kSecond = 1000;
constexpr uint32_t kHour = 3600 * kSecond;
constexpr FunctionCode kH = FunctionCode::kReadHoldingRegisters;
constexpr FunctionCode kI = FunctionCode::kReadInputRegisters;
constexpr FunctionCode kD = FunctionCode::kReadDiscreteInputs;
constexpr FunctionCode kC = FunctionCode::kReadCoils;

// Order matters: it is both the BatchId order and the tie-break priority.
constexpr std::array<Batch, kBatchCount> kBatches{{
    {BatchId::kControl, kH, 10700, 8, 20 * kSecond, "control"},
    {BatchId::kTemperatures, kI, 10211, 5, 20 * kSecond, "temperatures"},
    {BatchId::kSeasonAndAverage, kI, 11401, 20, 90 * kSecond, "season"},
    {BatchId::kAirflow, kI, 11600, 4, 90 * kSecond, "airflow"},
    {BatchId::kOutputs, kH, 10200, 6, 90 * kSecond, "outputs"},
    {BatchId::kAlarmsA, kD, 11100, 50, 60 * kSecond, "alarms-a"},
    {BatchId::kAlarmsB, kD, 11150, 35, 60 * kSecond, "alarms-b"},
    {BatchId::kConfig, kH, 10501, 15, 6 * kHour, "config"},
    {BatchId::kCoilConfig, kC, 10508, 3, 6 * kHour, "coil-config"},
    {BatchId::kFilterPeriod, kH, 10910, 1, 6 * kHour, "filter-period"},
    {BatchId::kCirculationDamper, kH, 11700, 1, 6 * kHour, "circulation-damper"},
    {BatchId::kBypassFitted, kH, 11800, 1, 6 * kHour, "bypass-fitted"},
    {BatchId::kClock, kI, 0x0004, 6, 6 * kHour, "clock"},
}};

}  // namespace

const Batch& batch(BatchId id) { return kBatches.at(index(id)); }

const std::array<Batch, kBatchCount>& allBatches() { return kBatches; }

}  // namespace atrea::poll
