// SPDX-License-Identifier: Apache-2.0
#include "atrea/webapi/json.hpp"

#include <gtest/gtest.h>

#include <array>

namespace atrea::webapi {
namespace {

TEST(Json, NestedStructures) {
  std::array<char, 128> buf{};
  JsonWriter j(buf.data(), buf.size());
  j.beginObject().key("a").number(1).key("b").beginArray().boolean(true).null().endArray();
  j.key("c").beginObject().key("d").string("x").endObject().endObject();
  ASSERT_TRUE(j.ok());
  EXPECT_EQ(j.view(), R"({"a":1,"b":[true,null],"c":{"d":"x"}})");
}

TEST(Json, Tenths) {
  std::array<char, 64> buf{};
  JsonWriter j(buf.data(), buf.size());
  j.beginArray().tenths(215).tenths(-55).tenths(-5).tenths(0).tenths(1300).endArray();
  EXPECT_EQ(j.view(), "[21.5,-5.5,-0.5,0.0,130.0]");
}

TEST(Json, EscapesStrings) {
  std::array<char, 64> buf{};
  JsonWriter j(buf.data(), buf.size());
  j.string("a\"b\\c\n\x01");
  EXPECT_EQ(j.view(), R"("a\"b\\c\u000a\u0001")");
}

TEST(Json, OverflowIsReportedNotTruncatedSilently) {
  std::array<char, 8> buf{};
  JsonWriter j(buf.data(), buf.size());
  j.beginObject().key("long-key").string("value").endObject();
  EXPECT_FALSE(j.ok());
  EXPECT_LT(j.size(), buf.size());
}

TEST(Json, UnbalancedIsNotOk) {
  std::array<char, 32> buf{};
  JsonWriter j(buf.data(), buf.size());
  j.beginObject();
  EXPECT_FALSE(j.ok());
  JsonWriter k(buf.data(), buf.size());
  k.endObject();
  EXPECT_FALSE(k.ok());
}

}  // namespace
}  // namespace atrea::webapi
