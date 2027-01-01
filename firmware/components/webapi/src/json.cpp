// SPDX-License-Identifier: Apache-2.0
#include "atrea/webapi/json.hpp"

#include <charconv>

namespace atrea::webapi {

JsonWriter::JsonWriter(char* buffer, std::size_t capacity) : buffer_(buffer), capacity_(capacity) {
  if (buffer_ == nullptr || capacity_ == 0) {
    overflow_ = true;
    capacity_ = 0;
  }
}

void JsonWriter::put(char c) {
  if (size_ + 1 >= capacity_) {  // keep room for the terminating NUL
    overflow_ = true;
    return;
  }
  buffer_[size_++] = c;
  buffer_[size_] = '\0';
}

void JsonWriter::put(std::string_view s) {
  for (const char c : s) {
    put(c);
  }
}

void JsonWriter::separator() {
  if (afterKey_) {
    afterKey_ = false;
    return;
  }
  if (depth_ > 0) {
    if (!first_.at(depth_ - 1)) {
      put(',');
    }
    first_.at(depth_ - 1) = false;
  }
}

void JsonWriter::open(char c) {
  separator();
  put(c);
  if (depth_ >= kMaxDepth) {
    overflow_ = true;
    return;
  }
  first_.at(depth_++) = true;
}

void JsonWriter::close(char c) {
  if (depth_ == 0) {
    overflow_ = true;
    return;
  }
  --depth_;
  put(c);
}

JsonWriter& JsonWriter::beginObject() {
  open('{');
  return *this;
}
JsonWriter& JsonWriter::endObject() {
  close('}');
  return *this;
}
JsonWriter& JsonWriter::beginArray() {
  open('[');
  return *this;
}
JsonWriter& JsonWriter::endArray() {
  close(']');
  return *this;
}

JsonWriter& JsonWriter::key(std::string_view name) {
  string(name);
  put(':');
  afterKey_ = true;
  return *this;
}

JsonWriter& JsonWriter::string(std::string_view value) {
  separator();
  put('"');
  constexpr std::string_view kHex = "0123456789abcdef";
  for (const char c : value) {
    const auto u = static_cast<unsigned char>(c);
    if (c == '"' || c == '\\') {
      put('\\');
      put(c);
    } else if (u < 0x20) {
      put("\\u00");
      put(kHex[u >> 4U]);
      put(kHex[u & 0x0FU]);
    } else {
      put(c);
    }
  }
  put('"');
  return *this;
}

JsonWriter& JsonWriter::number(int64_t value) {
  separator();
  std::array<char, 24> digits{};
  const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), value);
  put(std::string_view(digits.data(), static_cast<std::size_t>(result.ptr - digits.data())));
  return *this;
}

JsonWriter& JsonWriter::tenths(int32_t tenths) {
  separator();
  if (tenths < 0) {
    put('-');
  }
  const uint32_t magnitude = tenths < 0 ? static_cast<uint32_t>(-(static_cast<int64_t>(tenths)))
                                        : static_cast<uint32_t>(tenths);
  std::array<char, 16> digits{};
  const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), magnitude / 10);
  put(std::string_view(digits.data(), static_cast<std::size_t>(result.ptr - digits.data())));
  put('.');
  put(static_cast<char>('0' + magnitude % 10));
  return *this;
}

JsonWriter& JsonWriter::boolean(bool value) {
  separator();
  put(value ? "true" : "false");
  return *this;
}

JsonWriter& JsonWriter::null() {
  separator();
  put("null");
  return *this;
}

}  // namespace atrea::webapi
