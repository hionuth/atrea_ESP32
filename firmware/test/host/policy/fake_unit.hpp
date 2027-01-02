// SPDX-License-Identifier: Apache-2.0
//
// A unit for control tests: the control registers behave like the RD5 (docs/04 "Write
// procedure"), every write is recorded.
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "atrea/app/modbus_client.hpp"
#include "atrea/model/unit_state.hpp"
#include "atrea/poll/batches.hpp"

namespace atrea::policy::test {

struct Write {
  modbus::FunctionCode function;
  uint16_t address;
  uint16_t value;
  uint32_t atMs;
};

class FakeUnit final : public app::ModbusClient {
 public:
  modbus::Response read(modbus::FunctionCode /*function*/, uint16_t address,
                        uint16_t count) override {
    modbus::Response r;
    if (offline) {
      r.error = modbus::Error::kTimeout;
      return r;
    }
    r.count = count;
    if (address == 10700 && count == 8) {
      for (std::size_t i = 0; i < 4; ++i) {
        r.registers.at(i) = sources.at(i);
        r.registers.at(4 + i) = inEffect.at(i);
      }
    }
    return r;
  }

  modbus::Response writeSingleRegister(uint16_t address, uint16_t value) override {
    writes.push_back({modbus::FunctionCode::kWriteSingleRegister, address, value, *now});
    modbus::Response r;
    if (failWrites) {
      r.error = modbus::Error::kException;
      return r;
    }
    if (address >= 10708 && address <= 10711) {
      const std::size_t i = address - 10708;
      requests.at(i) = value;
      if (!forced && sources.at(i) != 1) {
        inEffect.at(i) = value;
      }
    } else if (address >= 10700 && address <= 10703) {
      const std::size_t i = address - 10700;
      sources.at(i) = value;
      if (!forced && value == 2) {
        inEffect.at(i) = requests.at(i);
      } else if (!forced && value == 1) {
        inEffect.at(i) = scheduled.at(i);
      }
    }
    return r;
  }

  modbus::Response writeSingleCoil(uint16_t address, bool value) override {
    writes.push_back({modbus::FunctionCode::kWriteSingleCoil, address,
                      static_cast<uint16_t>(value ? 1 : 0), *now});
    modbus::Response r;
    if (failWrites) {
      r.error = modbus::Error::kException;
    }
    return r;
  }

  std::array<uint16_t, 4> sources{0, 0, 0, 0};      // manual
  std::array<uint16_t, 4> inEffect{35, 2, 240, 0};  // 35 %, ventilation, 24.0 C, zone 1
  std::array<uint16_t, 4> requests{35, 2, 240, 0};
  std::array<uint16_t, 4> scheduled{50, 2, 220, 0};
  bool forced = false;  // start-up, run-down, defrost: requests don't take effect
  bool offline = false;
  bool failWrites = false;
  std::vector<Write> writes;
  const uint32_t* now = &zero_;

 private:
  uint32_t zero_ = 0;
};

/// A unit state whose configuration has been read: direct speed fan control, no VAV, no
/// circulation, heating season, online.
inline model::UnitState configuredState(
    uint32_t nowMs, rd5::FanControlMethod fan = rd5::FanControlMethod::kDirectSpeed) {
  model::UnitState s;
  s.link.online = true;
  s.link.lastOkMs = nowMs;
  s.config.fanControl = fan;
  for (auto id :
       {poll::BatchId::kConfig, poll::BatchId::kCoilConfig, poll::BatchId::kCirculationDamper,
        poll::BatchId::kSeasonAndAverage, poll::BatchId::kControl}) {
    s.updatedAtMs.at(poll::index(id)) = nowMs;
  }
  s.season = rd5::Season::kHeating;
  s.control.power = 35;
  s.control.mode = rd5::Mode::kVentilation;
  return s;
}

}  // namespace atrea::policy::test
