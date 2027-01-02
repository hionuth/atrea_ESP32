// SPDX-License-Identifier: Apache-2.0
#include "atrea/policy/write_policy.hpp"

#include <gtest/gtest.h>

#include "fake_unit.hpp"

namespace atrea::policy {
namespace {

using test::configuredState;

constexpr uint32_t kNow = 100'000;

Verdict verdict(const ControlRequest& r, const model::UnitState& s, bool enabled = true,
                const WriteBudget* budget = nullptr, uint32_t now = kNow) {
  return check(r, {&s, now, enabled, budget});
}

ControlRequest power(uint16_t v) { return {Action::kSetPower, v, Parameter::kPower}; }
ControlRequest mode(rd5::Mode m) {
  return {Action::kSetMode, static_cast<uint16_t>(m), Parameter::kPower};
}

TEST(WritePolicy, AllowListIsExactlyAdr0006) {
  for (uint16_t a = 10690; a < 10720; ++a) {
    const bool expected = (a >= 10700 && a <= 10703) || (a >= 10708 && a <= 10711);
    EXPECT_EQ(registerAllowed(a), expected) << a;
  }
  for (uint16_t a : {10501, 10510, 11401, 11700, 0, 65535}) {
    EXPECT_FALSE(registerAllowed(a)) << a;
  }
  EXPECT_TRUE(coilAllowed(10005));
  EXPECT_TRUE(coilAllowed(10007));
  for (uint16_t a : {10006, 10508, 10509, 10510}) {
    EXPECT_FALSE(coilAllowed(a)) << a;
  }
}

TEST(WritePolicy, PowerRangeFollowsTheFanControlMethod) {
  auto s = configuredState(kNow);
  EXPECT_EQ(verdict(power(0), s), Verdict::kAllowed);  // off
  EXPECT_EQ(verdict(power(11), s), Verdict::kPowerOutOfRange);
  EXPECT_EQ(verdict(power(12), s), Verdict::kAllowed);
  EXPECT_EQ(verdict(power(100), s), Verdict::kAllowed);
  EXPECT_EQ(verdict(power(101), s), Verdict::kPowerOutOfRange);
  EXPECT_EQ(verdict(power(35), s), Verdict::kNoOp);  // already in effect

  s.config.fanControl = rd5::FanControlMethod::kConstantFlow;
  EXPECT_EQ(verdict(power(1), s), Verdict::kAllowed);
  s.config.fanControl = rd5::FanControlMethod::kConstantPressure;
  EXPECT_EQ(verdict(power(2), s), Verdict::kAllowed);
  EXPECT_EQ(verdict(power(3), s), Verdict::kPowerOutOfRange);
  s.config.fanControl = rd5::FanControlMethod::kExternal;
  EXPECT_EQ(verdict(power(50), s), Verdict::kPowerReadOnly);
  s.config.fanControl = rd5::FanControlMethod::kConstantFlowR5;
  EXPECT_EQ(verdict(power(50), s), Verdict::kPowerReadOnly);
  s.config.fanControl.reset();
  EXPECT_EQ(verdict(power(50), s), Verdict::kPowerReadOnly);
}

TEST(WritePolicy, ModesFollowTheConfigurationAndSeason) {
  auto s = configuredState(kNow);
  EXPECT_EQ(verdict(mode(rd5::Mode::kOff), s), Verdict::kAllowed);
  EXPECT_EQ(verdict(mode(rd5::Mode::kAutomatic), s), Verdict::kAllowed);
  EXPECT_EQ(verdict(mode(rd5::Mode::kCirculation), s), Verdict::kModeUnavailable);  // no damper
  EXPECT_EQ(verdict(mode(rd5::Mode::kCirculationVentilation), s), Verdict::kModeUnavailable);
  EXPECT_EQ(verdict(mode(rd5::Mode::kNightPrecooling), s), Verdict::kModeUnavailable);  // heating
  EXPECT_EQ(verdict(mode(rd5::Mode::kVentilation), s), Verdict::kNoOp);
  EXPECT_EQ(verdict({Action::kSetMode, 8, Parameter::kPower}, s), Verdict::kModeUnavailable);

  s.config.circulationDamper = true;
  s.config.circulationVentilation = true;
  s.season = rd5::Season::kNonHeating;
  EXPECT_EQ(verdict(mode(rd5::Mode::kCirculation), s), Verdict::kAllowed);
  EXPECT_EQ(verdict(mode(rd5::Mode::kCirculationVentilation), s), Verdict::kAllowed);
  EXPECT_EQ(verdict(mode(rd5::Mode::kNightPrecooling), s), Verdict::kAllowed);

  s.config.vav = true;  // VAV box: only off, ventilation (and night precooling by season)
  for (auto m : {rd5::Mode::kAutomatic, rd5::Mode::kCirculation, rd5::Mode::kCirculationVentilation,
                 rd5::Mode::kDisbalance, rd5::Mode::kOverpressure}) {
    EXPECT_EQ(verdict(mode(m), s), Verdict::kModeUnavailable) << static_cast<int>(m);
  }
}

TEST(WritePolicy, RefusesWithoutControlFreshValuesOrConfiguration) {
  auto s = configuredState(kNow);
  EXPECT_EQ(verdict(power(50), s, false), Verdict::kControlDisabled);
  EXPECT_EQ(verdict(power(50), s, true, nullptr, kNow + kMaxControlAgeMs + 1), Verdict::kStale);
  s.link.online = false;
  EXPECT_EQ(verdict(power(50), s), Verdict::kUnitOffline);
  s = configuredState(kNow);
  s.updatedAtMs.at(poll::index(poll::BatchId::kCoilConfig)).reset();
  EXPECT_EQ(verdict(power(50), s), Verdict::kConfigUnknown);
}

TEST(WritePolicy, SourceOnlyManualOrSchedule) {
  const auto s = configuredState(kNow);  // sources manual
  EXPECT_EQ(verdict({Action::kSetSource, 1, Parameter::kPower}, s), Verdict::kAllowed);
  EXPECT_EQ(verdict({Action::kSetSource, 0, Parameter::kMode}, s), Verdict::kNoOp);
  EXPECT_EQ(verdict({Action::kSetSource, 2, Parameter::kPower}, s), Verdict::kSourceInvalid);
  EXPECT_EQ(verdict({Action::kSetSource, 1, static_cast<Parameter>(2)}, s),
            Verdict::kSourceInvalid);  // temperature/zone: not offered
}

TEST(WritePolicy, RateLimitAndDailyBudget) {
  const auto s = configuredState(kNow);
  WriteBudget budget(3);
  budget.record(10708, kNow);
  EXPECT_EQ(verdict(power(50), s, true, &budget), Verdict::kRateLimited);
  EXPECT_EQ(verdict(power(50), s, true, &budget, kNow + 9'999), Verdict::kRateLimited);
  EXPECT_EQ(verdict(mode(rd5::Mode::kOff), s, true, &budget), Verdict::kAllowed);  // other register
  budget.record(10709, kNow + 1);
  budget.record(10700, kNow + 2);
  EXPECT_EQ(budget.usedToday(kNow + 3), 3);
  EXPECT_EQ(verdict(mode(rd5::Mode::kOff), s, true, &budget, kNow + 20'000),
            Verdict::kBudgetExhausted);
  EXPECT_TRUE(budget.budgetLeft(kNow + kBudgetWindowMs + 1));  // a new 24 h window
}

}  // namespace
}  // namespace atrea::policy
