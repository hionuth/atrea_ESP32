// SPDX-License-Identifier: Apache-2.0
#include <cstring>

#include "atrea/webui/assets.hpp"

namespace atrea::webui {

const Asset* findAsset(std::string_view path) {
  path = path.substr(0, path.find('?'));
  if (path == "/") {
    path = "/index.html";
  }
  for (std::size_t i = 0; i < kAssetCount; ++i) {
    if (path == kAssets[i].path) {  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
      return &kAssets[i];           // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    }
  }
  return nullptr;
}

bool isPlaceholder() { return kAssetCount == 1 && !kAssets[0].gzipped; }

}  // namespace atrea::webui
