// SPDX-License-Identifier: Apache-2.0
//
// The newest log output in a fixed RAM buffer, for the diagnostics page
// (docs/03-firmware-design.md#logging-and-diagnostics). Not thread-safe: the platform wraps it in
// a lock. Terminal colour codes are dropped on the way in.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace atrea::diag {

template <std::size_t N>
class LogRing {
 public:
  /// Appends text (any number of lines or partial lines).
  void append(std::string_view text) {
    for (const char c : text) {
      if (inEscape_) {
        inEscape_ = c < '@' || c > '~' || c == '[';  // ESC [ ... up to the final byte
        continue;
      }
      if (c == '\x1b') {
        inEscape_ = true;
        continue;
      }
      if (c == '\r') {
        continue;
      }
      buffer_.at(total_ % N) = c;
      ++total_;
    }
  }

  /// Copies the newest complete lines that fit into `out` (at most `capacity` bytes) and returns
  /// the byte count. When older output was dropped, the copy starts at a line boundary.
  std::size_t copyNewest(char* out, std::size_t capacity) const {
    const std::size_t stored = total_ < N ? static_cast<std::size_t>(total_) : N;
    std::size_t take = stored < capacity ? stored : capacity;
    const uint64_t oldest = total_ - stored;
    uint64_t start = total_ - take;
    // Skip a partial first line. A byte before the oldest stored one is gone, so the oldest byte
    // can't count as a line start.
    if (start > 0) {
      while (take > 0 && (start == oldest || buffer_.at((start - 1) % N) != '\n')) {
        ++start;
        --take;
      }
    }
    for (std::size_t i = 0; i < take; ++i) {
      out[i] =
          buffer_.at((start + i) % N);  // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
    }
    return take;
  }

  [[nodiscard]] uint64_t totalBytes() const { return total_; }

 private:
  std::array<char, N> buffer_{};
  uint64_t total_ = 0;
  bool inEscape_ = false;
};

}  // namespace atrea::diag
