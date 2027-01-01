// SPDX-License-Identifier: Apache-2.0
#include "atrea/webapi/setup.hpp"

#include <gtest/gtest.h>

#include <string>

namespace atrea::webapi {
namespace {

std::string body(
    const std::string& ssid = "HomeWiFi", const std::string& wifiPass = "wifi-pass-123",
    const std::string& user = "admin", const std::string& pass = "correct horse battery",
    const std::string& units = R"([{"host":"192.0.2.10","port":502},{"host":"192.0.2.11"}])") {
  return R"({"wifi":{"ssid":")" + ssid + R"(","password":")" + wifiPass +
         R"("},"admin":{"username":")" + user + R"(","password":")" + pass + R"("},"units":)" +
         units + "}";
}

TEST(SetupHosts, Validation) {
  EXPECT_TRUE(validHost("192.0.2.10"));
  EXPECT_TRUE(validHost("atrea-380.local"));
  EXPECT_TRUE(validHost("unit1"));
  EXPECT_FALSE(validHost(""));
  EXPECT_FALSE(validHost("192.0.2"));
  EXPECT_FALSE(validHost("192.0.2.256"));
  EXPECT_FALSE(validHost("192.0.02.1"));  // leading zero (octal ambiguity)
  EXPECT_FALSE(validHost("192.0.2.1."));
  EXPECT_FALSE(validHost("-bad.local"));
  EXPECT_FALSE(validHost("has space"));
  EXPECT_FALSE(validHost("a..b"));
  EXPECT_FALSE(validHost(std::string(64, 'a')));
}

TEST(Setup, ParsesAValidRequest) {
  const SetupParse r = parseSetup(body());
  ASSERT_TRUE(r.ok()) << r.detail;
  EXPECT_STREQ(r.config.wifiSsid.data(), "HomeWiFi");
  EXPECT_STREQ(r.config.adminUsername.data(), "admin");
  EXPECT_STREQ(r.config.units[0].host.data(), "192.0.2.10");
  EXPECT_EQ(r.config.units[0].port, 502);
  EXPECT_EQ(r.config.units[1].port, 502);  // default
}

TEST(Setup, OneUnitMayBeLeftEmpty) {
  const SetupParse r =
      parseSetup(body("HomeWiFi", "wifi-pass-123", "admin", "correct horse battery",
                      R"([{"host":"10.0.0.5","port":5020},{"host":""}])"));
  ASSERT_TRUE(r.ok()) << r.detail;
  EXPECT_EQ(r.config.units[0].port, 5020);
  EXPECT_STREQ(r.config.units[1].host.data(), "");
}

TEST(Setup, EmptyAdminKeepsAccountsOnlyInFallback) {
  const std::string noAdmin = body("HomeWiFi", "wifi-pass-123", "", "");
  EXPECT_EQ(parseSetup(noAdmin).problem, SetupProblem::kAdminUsername);  // first setup: required
  const SetupParse fallback = parseSetup(noAdmin, true);
  ASSERT_TRUE(fallback.ok()) << fallback.detail;
  EXPECT_TRUE(fallback.config.keepAccounts);
  const SetupParse replace = parseSetup(body(), true);  // filled in: replaces the accounts
  ASSERT_TRUE(replace.ok());
  EXPECT_FALSE(replace.config.keepAccounts);
  // Only one of the two fields filled in is a mistake, not "keep".
  EXPECT_EQ(parseSetup(body("HomeWiFi", "wifi-pass-123", "admin", ""), true).problem,
            SetupProblem::kAdminPassword);
}

TEST(SetupConfirmation, ButtonWithinWindowConfirms) {
  SetupConfirmation c;
  EXPECT_EQ(c.status(0).state, SetupConfirmation::State::kIdle);
  EXPECT_FALSE(c.confirm(0).has_value());  // nothing pending: the button does nothing
  const SetupParse parsed = parseSetup(body());
  ASSERT_TRUE(parsed.ok());
  uint32_t remaining = 0;
  ASSERT_TRUE(c.submit(parsed.config, 100, remaining));
  EXPECT_EQ(remaining, SetupConfirmation::kWindowS);
  const auto s = c.status(130);
  EXPECT_EQ(s.state, SetupConfirmation::State::kWaiting);
  EXPECT_EQ(s.remainingS, 30U);
  EXPECT_STREQ(s.ssid.data(), "HomeWiFi");
  const auto cfg = c.confirm(159);
  ASSERT_TRUE(cfg.has_value());
  EXPECT_STREQ(cfg->wifiSsid.data(), "HomeWiFi");
  EXPECT_EQ(c.status(160).state, SetupConfirmation::State::kConfirmed);
  EXPECT_FALSE(c.submit(parsed.config, 200, remaining));  // confirmed: no more submissions
  EXPECT_FALSE(c.confirm(161).has_value());               // and no second confirmation
}

TEST(SetupConfirmation, ExpiresAndRefusesOthersWhileWaiting) {
  SetupConfirmation c;
  const SetupParse first = parseSetup(body("FirstNet"));
  const SetupParse second = parseSetup(body("SecondNet"));
  uint32_t remaining = 0;
  ASSERT_TRUE(c.submit(first.config, 0, remaining));
  EXPECT_FALSE(c.submit(second.config, 20, remaining));  // can't swap in another submission
  EXPECT_EQ(remaining, 40U);
  EXPECT_STREQ(c.status(20).ssid.data(), "FirstNet");
  EXPECT_EQ(c.status(60).state, SetupConfirmation::State::kExpired);
  EXPECT_FALSE(c.confirm(60).has_value());              // too late
  ASSERT_TRUE(c.submit(second.config, 61, remaining));  // a new try after expiry
  EXPECT_STREQ(c.status(61).ssid.data(), "SecondNet");
  EXPECT_STREQ(toString(SetupConfirmation::State::kExpired), "expired");
}

struct Bad {
  const char* name;
  std::string json;
  SetupProblem expected;
};

class SetupRejects : public ::testing::TestWithParam<Bad> {};

TEST_P(SetupRejects, Request) {
  const SetupParse r = parseSetup(GetParam().json);
  EXPECT_EQ(r.problem, GetParam().expected) << r.detail;
  EXPECT_STRNE(r.detail, "");
  EXPECT_STREQ(r.config.adminPassword.data(), "");  // no partial secrets kept
}

INSTANTIATE_TEST_SUITE_P(
    Setup, SetupRejects,
    ::testing::Values(Bad{"notJson", "nope", SetupProblem::kBadJson},
                      Bad{"noSsid", body(""), SetupProblem::kWifiSsid},
                      Bad{"longSsid", body(std::string(33, 's')), SetupProblem::kWifiSsid},
                      Bad{"shortWifiPass", body("HomeWiFi", "short"), SetupProblem::kWifiPassword},
                      Bad{"badUser", body("HomeWiFi", "wifi-pass-123", "bad user"),
                          SetupProblem::kAdminUsername},
                      Bad{"weakPass", body("HomeWiFi", "wifi-pass-123", "admin", "password1234"),
                          SetupProblem::kAdminPassword},
                      Bad{"badHost",
                          body("HomeWiFi", "wifi-pass-123", "admin", "correct horse battery",
                               R"([{"host":"not a host"},{"host":""}])"),
                          SetupProblem::kUnitHost},
                      Bad{"badPort",
                          body("HomeWiFi", "wifi-pass-123", "admin", "correct horse battery",
                               R"([{"host":"10.0.0.5","port":70000},{"host":""}])"),
                          SetupProblem::kUnitPort},
                      Bad{"fractionalPort",
                          body("HomeWiFi", "wifi-pass-123", "admin", "correct horse battery",
                               R"([{"host":"10.0.0.5","port":50.5},{"host":""}])"),
                          SetupProblem::kUnitPort},
                      Bad{"noUnits",
                          body("HomeWiFi", "wifi-pass-123", "admin", "correct horse battery",
                               R"([{"host":""},{"host":""}])"),
                          SetupProblem::kNoUnit},
                      Bad{"oneEntry",
                          body("HomeWiFi", "wifi-pass-123", "admin", "correct horse battery",
                               R"([{"host":"10.0.0.5"}])"),
                          SetupProblem::kNoUnit}),
    [](const auto& info) { return std::string(info.param.name); });

}  // namespace
}  // namespace atrea::webapi
