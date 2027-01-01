// SPDX-License-Identifier: Apache-2.0
#include "atrea/rd5/alarms.hpp"

#include <algorithm>
#include <array>

namespace atrea::rd5 {
namespace {

constexpr Severity kA = Severity::kAlarm;
constexpr Severity kU = Severity::kWarning;

// Sorted by address.
constexpr std::array<AlarmInfo, 66> kAlarms{{
    {11100, kA, "Unit overheating"},
    {11101, kA, "Orientation not set"},
    {11102, kA, "Heater type not set"},
    {11103, kA, "2nd frost protection"},
    {11104, kA, "STP contact active"},
    {11105, kA, "DP1 pressure gauge failure"},
    {11106, kA, "DP2 pressure gauge failure"},
    {11107, kA, "TU1 sensor failure"},
    {11108, kA, "TU2 sensor failure"},
    {11109, kA, "TEa sensor failure"},
    {11110, kA, "TEb sensor failure"},
    {11111, kA, "TA2 sensor failure"},
    {11112, kA, "Communication failure with RD-IO"},
    {11114, kA, "Unbalanced flow"},
    {11115, kA, "1st frost protection"},
    {11116, kA, "Interior sensor failure"},
    {11117, kU, "Recuperator frost"},
    {11118, kU, "Recuperator defrosting"},
    {11119, kU, "High tariff"},
    {11120, kU, "Insufficient flow"},
    {11121, kU, "Insufficient primary heating performance"},
    {11122, kU, "Clogged filter"},
    {11123, kU, "Analog input IN1 failure"},
    {11124, kU, "Analog input IN2 failure"},
    {11125, kU, "Analog input INk1/1 failure"},
    {11126, kU, "Analog input INk2/1 failure"},
    {11127, kU, "Analog input INk3/1 failure"},
    {11128, kU, "Analog input INk4/1 failure"},
    {11129, kU, "Analog input INk1/2 failure"},
    {11130, kU, "Analog input INk2/2 failure"},
    {11131, kU, "Analog input INk3/2 failure"},
    {11132, kU, "Analog input INk4/2 failure"},
    {11140, kU, "Unit not operational"},
    {11141, kA, "Missing configuration file"},
    {11143, kA, "Insufficient preheating performance"},
    {11144, kA, "Unauthorised combination of heaters"},
    {11145, kA, "DP3 pressure gauge failure"},
    {11146, kA, "External pressure gauge failure"},
    {11147, kA, "RD5-K/1 module failure"},
    {11148, kA, "RD5-K/2 module failure"},
    {11149, kA, "Defrosting the CH"},
    {11150, kA, "TRk1 sensor failure (module 1)"},
    {11151, kA, "TRk2 sensor failure (module 1)"},
    {11152, kA, "TRk3 sensor failure (module 1)"},
    {11153, kA, "TRk4 sensor failure (module 1)"},
    {11154, kA, "TRk5 sensor failure (module 1)"},
    {11155, kA, "TRk1 sensor failure (module 2)"},
    {11156, kA, "TRk2 sensor failure (module 2)"},
    {11157, kA, "TRk3 sensor failure (module 2)"},
    {11158, kA, "TRk4 sensor failure (module 2)"},
    {11159, kA, "TRk5 sensor failure (module 2)"},
    {11160, kU, "Update in progress"},
    {11162, kA, "Unauthorised cooling configuration"},
    {11165, kU, "Safe mode active"},
    {11166, kA, "Frost protection - capillary"},
    {11167, kA, "Frost protection configuration"},
    {11168, kU, "Incomplete learning"},
    {11169, kA, "T-ODA sensor failure"},
    {11170, kA, "T-ETA/T-IDA sensor failure"},
    {11171, kU, "Cooling not available"},
    {11172, kA, "Heating not available"},
    {11173, kU, "Evaporation active"},
    {11174, kU, "Increased performance during flooding"},
    {11175, kA, "Unauthorised flow settings"},
    {11183, kU, "Filter change interval reached"},
    {11184, kU, "Filter test configuration"},
}};

}  // namespace

const AlarmInfo* findAlarm(uint16_t address) {
  const auto* it = std::find_if(kAlarms.begin(), kAlarms.end(),
                                [address](const AlarmInfo& a) { return a.address == address; });
  return it == kAlarms.end() ? nullptr : it;
}

std::size_t alarmCount() { return kAlarms.size(); }

const AlarmInfo& alarmAt(std::size_t index) { return kAlarms.at(index); }

}  // namespace atrea::rd5
