// SPDX-License-Identifier: Apache-2.0
#include "atrea/webapi/ota.hpp"

#include <charconv>
#include <cstring>

namespace atrea::webapi {
namespace {

// ESP-IDF app image layout (esp_image_format.h, esp_app_desc.h).
constexpr uint8_t kImageMagic = 0xE9;
constexpr std::size_t kChipIdOffset = 12;  // esp_image_header_t::chip_id (uint16)
constexpr uint16_t kChipIdEsp32 = 0x0000;
constexpr std::size_t kAppDescOffset = 24 + 8;  // image header + first segment header
constexpr uint32_t kAppDescMagic = 0xABCD5432;
constexpr std::size_t kVersionOffset =
    kAppDescOffset + 4 + 4 + 8;  // magic, secure_version, reserv1
constexpr std::size_t kProjectOffset = kVersionOffset + 32;
constexpr std::size_t kFieldSize = 32;

uint32_t le32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8U) |
         (static_cast<uint32_t>(p[2]) << 16U) | (static_cast<uint32_t>(p[3]) << 24U);
}

// Copies a fixed-size, possibly unterminated char field; false if it isn't printable text.
bool copyField(const uint8_t* src, std::array<char, kFieldSize + 1>& out) {
  out.fill('\0');
  for (std::size_t i = 0; i < kFieldSize && src[i] != 0; ++i) {
    if (src[i] < 0x20 || src[i] > 0x7E) {
      return false;
    }
    out.at(i) = static_cast<char>(src[i]);
  }
  return true;
}

struct Version {
  uint32_t major = 0;
  uint32_t minor = 0;
  uint32_t patch = 0;
  std::string_view pre;  // after '-', empty for a release
};

std::optional<uint32_t> number(std::string_view& s) {
  uint32_t v = 0;
  const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc{} || ptr == s.data()) {
    return std::nullopt;
  }
  s.remove_prefix(static_cast<std::size_t>(ptr - s.data()));
  return v;
}

std::optional<Version> parse(std::string_view s) {
  if (!s.empty() && s.front() == 'v') {
    s.remove_prefix(1);  // tags are vX.Y.Z
  }
  Version v;
  const auto major = number(s);
  if (!major || s.empty() || s.front() != '.') {
    return std::nullopt;
  }
  s.remove_prefix(1);
  const auto minor = number(s);
  if (!minor || s.empty() || s.front() != '.') {
    return std::nullopt;
  }
  s.remove_prefix(1);
  const auto patch = number(s);
  if (!patch) {
    return std::nullopt;
  }
  if (!s.empty()) {
    if (s.front() != '-' || s.size() == 1) {
      return std::nullopt;
    }
    v.pre = s.substr(1);
  }
  v.major = *major;
  v.minor = *minor;
  v.patch = *patch;
  return v;
}

int cmp(uint32_t a, uint32_t b) { return static_cast<int>(a > b) - static_cast<int>(a < b); }

int sign(int v) { return static_cast<int>(v > 0) - static_cast<int>(v < 0); }

}  // namespace

std::optional<ImageInfo> readImageInfo(const uint8_t* data, std::size_t size) {
  if (data == nullptr || size < kImageHeaderBytes || data[0] != kImageMagic ||
      (static_cast<uint16_t>(data[kChipIdOffset]) |
       static_cast<uint16_t>(data[kChipIdOffset + 1] << 8U)) != kChipIdEsp32 ||
      le32(data + kAppDescOffset) != kAppDescMagic) {
    return std::nullopt;
  }
  ImageInfo info;
  if (!copyField(data + kVersionOffset, info.version) ||
      !copyField(data + kProjectOffset, info.projectName)) {
    return std::nullopt;
  }
  return info;
}

std::optional<int> compareVersions(std::string_view a, std::string_view b) {
  const auto va = parse(a);
  const auto vb = parse(b);
  if (!va || !vb) {
    return std::nullopt;
  }
  if (const int c = cmp(va->major, vb->major); c != 0) {
    return c;
  }
  if (const int c = cmp(va->minor, vb->minor); c != 0) {
    return c;
  }
  if (const int c = cmp(va->patch, vb->patch); c != 0) {
    return c;
  }
  if (va->pre.empty() || vb->pre.empty()) {
    return cmp(va->pre.empty() ? 1U : 0U, vb->pre.empty() ? 1U : 0U);  // release > pre-release
  }
  return sign(va->pre.compare(vb->pre));
}

OtaProblem checkImage(const uint8_t* header, std::size_t headerSize, std::size_t declaredSize,
                      const OtaPolicy& policy, ImageInfo* info) {
  const auto image = readImageInfo(header, headerSize);
  if (!image) {
    return OtaProblem::kNotAnImage;
  }
  if (info != nullptr) {
    *info = *image;
  }
  if (policy.projectName != image->projectName.data()) {
    return OtaProblem::kWrongProject;
  }
  if (declaredSize > policy.maxImageSize) {
    return OtaProblem::kTooLarge;
  }
  const auto order = compareVersions(image->version.data(), policy.currentVersion);
  if (!order) {
    return OtaProblem::kBadVersion;
  }
  if (*order < 0 && !policy.allowDowngrade) {
    return OtaProblem::kDowngrade;
  }
  return OtaProblem::kNone;
}

const char* toString(OtaProblem problem) {
  switch (problem) {
    case OtaProblem::kNone:
      return "ok";
    case OtaProblem::kNotAnImage:
      return "this file is not a firmware image for the controller";
    case OtaProblem::kWrongProject:
      return "this firmware was built for another project";
    case OtaProblem::kBadVersion:
      return "the firmware version is not in the form MAJOR.MINOR.PATCH";
    case OtaProblem::kDowngrade:
      return "this firmware is older than the running one; tick \"allow an older version\" to "
             "install it anyway";
    case OtaProblem::kTooLarge:
      return "the firmware image is too large for the update partition";
  }
  return "invalid firmware image";
}

}  // namespace atrea::webapi
