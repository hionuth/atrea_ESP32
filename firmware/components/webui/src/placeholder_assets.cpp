// SPDX-License-Identifier: Apache-2.0
// Used when the web app hasn't been built (see firmware/components/webui/CMakeLists.txt).
#include "atrea/webui/assets.hpp"

namespace atrea::webui {
namespace {
constexpr char kPage[] =  // NOLINT(cppcoreguidelines-avoid-c-arrays,modernize-avoid-c-arrays)
    "<!doctype html><html lang=\"en\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>Atrea</title></head><body><h1>Atrea controller</h1>"
    "<p>This firmware was built without the web app. Build it with <code>npm run build</code> "
    "and <code>node scripts/embed.mjs</code> in <code>web/</code>, then rebuild the firmware.</p>"
    "</body></html>";
}  // namespace

// NOLINTNEXTLINE(cppcoreguidelines-avoid-c-arrays,modernize-avoid-c-arrays)
const Asset kAssets[] = {
    {"/index.html", "text/html; charset=utf-8", reinterpret_cast<const uint8_t*>(kPage),  // NOLINT
     sizeof(kPage) - 1, false, false},
};
const std::size_t kAssetCount = 1;

}  // namespace atrea::webui
