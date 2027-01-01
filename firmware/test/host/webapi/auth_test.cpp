// SPDX-License-Identifier: Apache-2.0
#include "atrea/webapi/auth.hpp"

#include <gtest/gtest.h>

#include <vector>

namespace atrea::webapi {
namespace {

constexpr uint32_t kFastIterations = 10;  // tests only; the device uses ~20k

TEST(PasswordPolicy, Rules) {
  EXPECT_EQ(checkPasswordPolicy("admin", "short"), PasswordProblem::kTooShort);
  EXPECT_EQ(checkPasswordPolicy("admin", std::string(65, 'x') + "y"), PasswordProblem::kTooLong);
  EXPECT_EQ(checkPasswordPolicy("administrator", "Administrator"),
            PasswordProblem::kSameAsUsername);
  EXPECT_EQ(checkPasswordPolicy("admin", "Password1234"), PasswordProblem::kCommon);
  EXPECT_EQ(checkPasswordPolicy("admin", "aaaaaaaaaaaaaa"), PasswordProblem::kCommon);
  EXPECT_EQ(checkPasswordPolicy("admin", "correct horse battery"), PasswordProblem::kNone);
  EXPECT_STRNE(toString(PasswordProblem::kCommon), "ok");
}

TEST(Usernames, Validation) {
  EXPECT_TRUE(validUsername("ionut.h-2_x"));
  EXPECT_FALSE(validUsername(""));
  EXPECT_FALSE(validUsername("has space"));
  EXPECT_FALSE(validUsername("quote\""));
  EXPECT_FALSE(validUsername(std::string(32, 'a')));
}

TEST(Passwords, HashAndVerify) {
  const auto h = hashPassword("correct horse battery", kFastIterations);
  ASSERT_TRUE(h.has_value());
  EXPECT_TRUE(verifyPassword("correct horse battery", *h));
  EXPECT_FALSE(verifyPassword("correct horse batterz", *h));
  const auto h2 = hashPassword("correct horse battery", kFastIterations);
  EXPECT_NE(h->salt, h2->salt);  // random salt per hash
  EXPECT_NE(h->hash, h2->hash);
  PasswordHash unset;
  EXPECT_FALSE(verifyPassword("anything", unset));
}

TEST(UserStore, AddFindAndLimits) {
  UserStore store;
  EXPECT_EQ(store.add("admin", "correct horse battery", Role::kAdmin, kFastIterations),
            UserStore::Result::kOk);
  EXPECT_EQ(store.add("admin", "another good phrase", Role::kViewer, kFastIterations),
            UserStore::Result::kExists);
  EXPECT_EQ(store.add("bad name", "correct horse battery", Role::kViewer, kFastIterations),
            UserStore::Result::kInvalidName);
  EXPECT_EQ(store.add("viewer", "short", Role::kViewer, kFastIterations),
            UserStore::Result::kWeakPassword);
  for (const char* n : {"v1", "v2", "v3"}) {
    EXPECT_EQ(store.add(n, "correct horse battery", Role::kViewer, kFastIterations),
              UserStore::Result::kOk);
  }
  EXPECT_EQ(store.add("v4", "correct horse battery", Role::kViewer, kFastIterations),
            UserStore::Result::kFull);
  ASSERT_NE(store.find("admin"), nullptr);
  EXPECT_EQ(store.find("admin")->role, Role::kAdmin);
  EXPECT_EQ(store.find("nobody"), nullptr);
  EXPECT_EQ(store.iterationsHint(), kFastIterations);
}

TEST(UserStore, SerializeRoundTripAndRejectsCorruption) {
  UserStore store;
  ASSERT_EQ(store.add("admin", "correct horse battery", Role::kAdmin, kFastIterations),
            UserStore::Result::kOk);
  ASSERT_EQ(store.add("viewer", "another good phrase", Role::kViewer, kFastIterations),
            UserStore::Result::kOk);
  std::vector<uint8_t> blob(UserStore::kSerializedMax);
  const std::size_t n = store.serialize(blob.data(), blob.size());
  ASSERT_GT(n, 0U);
  UserStore loaded;
  ASSERT_TRUE(loaded.deserialize(blob.data(), n));
  ASSERT_EQ(loaded.size(), 2U);
  EXPECT_TRUE(verifyPassword("another good phrase", loaded.find("viewer")->password));

  auto corrupt = blob;
  corrupt[0] = 2;  // unknown version
  EXPECT_FALSE(loaded.deserialize(corrupt.data(), n));
  EXPECT_FALSE(loaded.deserialize(blob.data(), n - 1));  // truncated
  corrupt = blob;
  corrupt[2] = ' ';  // invalid username
  EXPECT_FALSE(loaded.deserialize(corrupt.data(), n));
  EXPECT_EQ(loaded.size(), 2U);                     // unchanged after failures
  EXPECT_EQ(store.serialize(blob.data(), 10), 0U);  // too small
}

TEST(Sessions, CreateValidateRevoke) {
  SessionManager sm;
  const auto token = sm.create("admin", Role::kAdmin, 100);
  const auto info = sm.validate(token.data(), 101);
  ASSERT_TRUE(info.has_value());
  EXPECT_STREQ(info->user.data(), "admin");
  EXPECT_FALSE(sm.validate("not-a-token", 101).has_value());
  EXPECT_FALSE(sm.validate(std::string(64, 'z'), 101).has_value());  // not hex
  sm.revoke(token.data());
  EXPECT_FALSE(sm.validate(token.data(), 102).has_value());
}

TEST(Sessions, IdleAndAbsoluteExpiry) {
  SessionManager sm;
  const auto idle = sm.create("a", Role::kViewer, 0);
  EXPECT_FALSE(sm.validate(idle.data(), kSessionIdleS).has_value());

  const auto active = sm.create("b", Role::kViewer, 0);
  uint32_t t = 0;
  while (t + kSessionIdleS / 2 < kSessionAbsoluteS) {  // keep it busy
    t += kSessionIdleS / 2;
    ASSERT_TRUE(sm.validate(active.data(), t).has_value()) << t;
  }
  EXPECT_FALSE(sm.validate(active.data(), kSessionAbsoluteS).has_value());
}

TEST(Sessions, EvictsOldestWhenFullAndRevokesByUser) {
  SessionManager sm;
  std::vector<SessionToken> tokens;
  for (uint32_t i = 0; i < kMaxSessions + 1; ++i) {
    tokens.push_back(sm.create(i % 2 ? "a" : "b", Role::kViewer, i));
  }
  EXPECT_FALSE(sm.validate(tokens.front().data(), 20).has_value());  // oldest evicted
  EXPECT_TRUE(sm.validate(tokens.back().data(), 20).has_value());
  EXPECT_EQ(sm.activeCount(20), kMaxSessions);
  sm.revokeUser("a");
  EXPECT_EQ(sm.activeCount(20), kMaxSessions / 2);
}

TEST(Throttle, BackoffPerAddressAfterFreeFailures) {
  LoginThrottle t;
  constexpr uint32_t kIp = 0x0A000001;
  for (uint32_t i = 0; i < LoginThrottle::kFreeFailures - 1; ++i) {
    t.recordFailure(kIp, 100);
    EXPECT_EQ(t.retryAfter(kIp, 100), 0U);
  }
  t.recordFailure(kIp, 100);  // 5th failure: 1 s
  EXPECT_EQ(t.retryAfter(kIp, 100), 1U);
  EXPECT_EQ(t.retryAfter(kIp, 101), 0U);
  t.recordFailure(kIp, 101);  // 6th: 2 s
  EXPECT_EQ(t.retryAfter(kIp, 101), 2U);
  EXPECT_EQ(t.retryAfter(0x0A000002, 101), 0U);  // other address unaffected
  t.recordSuccess(kIp);
  EXPECT_EQ(t.retryAfter(kIp, 101), 0U);
}

TEST(Throttle, BackoffIsCapped) {
  LoginThrottle t;
  for (uint32_t i = 0; i < 40; ++i) {
    t.recordFailure(7, 0);
  }
  EXPECT_LE(t.retryAfter(7, 0), LoginThrottle::kMaxBackoffS);
}

TEST(Throttle, GlobalLimitAcrossAddresses) {
  LoginThrottle t;
  for (uint32_t i = 0; i < LoginThrottle::kGlobalLimit; ++i) {
    t.recordFailure(1000 + i, 50);  // one failure each from many addresses
  }
  EXPECT_GT(t.retryAfter(999, 50), 0U);
  EXPECT_EQ(t.retryAfter(999, 50 + LoginThrottle::kGlobalWindowS), 0U);
}

}  // namespace
}  // namespace atrea::webapi
