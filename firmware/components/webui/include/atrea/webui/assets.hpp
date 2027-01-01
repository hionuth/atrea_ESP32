// SPDX-License-Identifier: Apache-2.0
//
// The web app embedded in the firmware (generated from web/dist by web/scripts/embed.mjs).
// Without a web build, a placeholder page is embedded so the firmware still builds.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace atrea::webui {

struct Asset {
  const char* path;      // "/index.html", "/assets/index-abc123.js", ...
  const char* mimeType;  // Content-Type
  const uint8_t* data;
  std::size_t size;
  bool gzipped;    // serve with Content-Encoding: gzip
  bool immutable;  // content-hashed file: may be cached forever
};

extern const Asset kAssets[];  // NOLINT(cppcoreguidelines-avoid-c-arrays,modernize-avoid-c-arrays)
extern const std::size_t kAssetCount;

/// Finds the asset for a request path. "/" maps to "/index.html"; a query string is ignored.
[[nodiscard]] const Asset* findAsset(std::string_view path);

/// True if the embedded app is the placeholder (no web build at firmware build time).
[[nodiscard]] bool isPlaceholder();

}  // namespace atrea::webui
