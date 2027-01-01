// SPDX-License-Identifier: Apache-2.0
//
// Bounded JSON writer: writes into a caller-owned buffer, never allocates, and reports
// overflow instead of truncating silently.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace atrea::webapi {

class JsonWriter {
 public:
  JsonWriter(char* buffer, std::size_t capacity);

  JsonWriter& beginObject();
  JsonWriter& endObject();
  JsonWriter& beginArray();
  JsonWriter& endArray();
  JsonWriter& key(std::string_view name);
  JsonWriter& string(std::string_view value);
  JsonWriter& number(int64_t value);
  JsonWriter& tenths(int32_t tenths);  // fixed one decimal: -55 -> -5.5
  JsonWriter& boolean(bool value);
  JsonWriter& null();

  [[nodiscard]] bool ok() const { return !overflow_ && depth_ == 0; }
  [[nodiscard]] std::size_t size() const { return size_; }
  [[nodiscard]] std::string_view view() const { return {buffer_, size_}; }

 private:
  void separator();
  void put(char c);
  void put(std::string_view s);
  void open(char c);
  void close(char c);

  static constexpr std::size_t kMaxDepth = 8;
  char* buffer_;
  std::size_t capacity_;
  std::size_t size_ = 0;
  bool overflow_ = false;
  bool afterKey_ = false;
  std::size_t depth_ = 0;
  std::array<bool, kMaxDepth> first_{};
};

}  // namespace atrea::webapi
