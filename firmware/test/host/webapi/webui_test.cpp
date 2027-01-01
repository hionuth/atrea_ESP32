// SPDX-License-Identifier: Apache-2.0
#include <gtest/gtest.h>

#include <string_view>

#include "atrea/webui/assets.hpp"

namespace atrea::webui {
namespace {

TEST(WebUi, RootMapsToIndexAndQueriesAreIgnored) {
  const Asset* index = findAsset("/");
  ASSERT_NE(index, nullptr);
  EXPECT_STREQ(index->path, "/index.html");
  EXPECT_EQ(findAsset("/index.html?v=2"), index);
  EXPECT_EQ(std::string_view(index->mimeType).substr(0, 9), "text/html");
  EXPECT_FALSE(index->immutable);  // index.html must always be revalidated
  EXPECT_GT(index->size, 0U);
}

TEST(WebUi, UnknownPathsAreNotFound) {
  EXPECT_EQ(findAsset("/nope"), nullptr);
  EXPECT_EQ(findAsset("/api/units"), nullptr);
  EXPECT_EQ(findAsset("/../../etc/passwd"), nullptr);
}

TEST(WebUi, OnlyContentHashedAssetsAreImmutable) {
  for (std::size_t i = 0; i < kAssetCount; ++i) {
    const Asset& a = kAssets[i];  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    EXPECT_EQ(a.immutable, std::string_view(a.path).rfind("/assets/", 0) == 0) << a.path;
  }
}

}  // namespace
}  // namespace atrea::webui
