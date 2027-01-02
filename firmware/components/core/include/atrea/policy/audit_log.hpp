// SPDX-License-Identifier: Apache-2.0
//
// Who changed what and when (F2.4): the newest control actions in a fixed ring, stored in NVS
// by the platform after each finished job.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace atrea::policy {

struct AuditEntry {
  uint32_t epochS = 0;   // wall-clock time, 0 if the clock wasn't synced
  uint32_t uptimeS = 0;  // seconds since boot, for entries without wall-clock time
  std::array<char, 16> user{};
  uint8_t unit = 0;    // 1-based
  uint8_t action = 0;  // policy::Action
  uint8_t parameter = 0;
  uint8_t result = 0;  // policy::JobState
  uint16_t value = 0;
  uint16_t previous = 0;
};

template <std::size_t N>
class AuditLog {
 public:
  static constexpr uint8_t kFormat = 1;
  static constexpr std::size_t kRecordSize = 4 + 4 + 16 + 4 + 2 + 2;
  static constexpr std::size_t kSerializedMax = 2 + N * kRecordSize;

  void add(const AuditEntry& e) {
    entries_.at(next_) = e;
    next_ = (next_ + 1) % N;
    if (count_ < N) {
      ++count_;
    }
  }
  [[nodiscard]] std::size_t size() const { return count_; }
  /// 0 = newest.
  [[nodiscard]] const AuditEntry& newest(std::size_t i) const {
    return entries_.at((next_ + N - 1 - i) % N);
  }

  /// Versioned binary form, oldest first. Returns bytes written (0 if `capacity` is too small).
  std::size_t serialize(uint8_t* out, std::size_t capacity) const {
    const std::size_t need = 2 + count_ * kRecordSize;
    if (capacity < need) {
      return 0;
    }
    std::size_t p = 0;
    out[p++] = kFormat;                       // NOLINT
    out[p++] = static_cast<uint8_t>(count_);  // NOLINT
    for (std::size_t i = count_; i-- > 0;) {
      const AuditEntry& e = newest(i);
      put32(out, p, e.epochS);
      put32(out, p, e.uptimeS);
      std::memcpy(out + p, e.user.data(), e.user.size());  // NOLINT
      p += e.user.size();
      out[p++] = e.unit;       // NOLINT
      out[p++] = e.action;     // NOLINT
      out[p++] = e.parameter;  // NOLINT
      out[p++] = e.result;     // NOLINT
      put16(out, p, e.value);
      put16(out, p, e.previous);
    }
    return p;
  }

  /// Replaces the log with a serialized form; false (log unchanged) if it isn't valid.
  bool deserialize(const uint8_t* data, std::size_t size) {
    if (size < 2 || data[0] != kFormat || data[1] > N ||  // NOLINT
        size != 2 + static_cast<std::size_t>(data[1]) * kRecordSize) {
      return false;
    }
    AuditLog fresh;
    std::size_t p = 2;
    for (std::size_t i = 0; i < data[1]; ++i) {  // NOLINT
      AuditEntry e;
      e.epochS = get32(data, p);
      e.uptimeS = get32(data, p);
      std::memcpy(e.user.data(), data + p, e.user.size());  // NOLINT
      e.user.back() = '\0';
      p += e.user.size();
      e.unit = data[p++];       // NOLINT
      e.action = data[p++];     // NOLINT
      e.parameter = data[p++];  // NOLINT
      e.result = data[p++];     // NOLINT
      e.value = get16(data, p);
      e.previous = get16(data, p);
      fresh.add(e);
    }
    *this = fresh;
    return true;
  }

 private:
  static void put32(uint8_t* out, std::size_t& p, uint32_t v) {
    for (int i = 0; i < 4; ++i) {
      out[p++] = static_cast<uint8_t>(v >> (8 * i));  // NOLINT
    }
  }
  static void put16(uint8_t* out, std::size_t& p, uint16_t v) {
    out[p++] = static_cast<uint8_t>(v);       // NOLINT
    out[p++] = static_cast<uint8_t>(v >> 8);  // NOLINT
  }
  static uint32_t get32(const uint8_t* in, std::size_t& p) {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
      v |= static_cast<uint32_t>(in[p++]) << (8 * i);  // NOLINT
    }
    return v;
  }
  static uint16_t get16(const uint8_t* in, std::size_t& p) {
    const auto v = static_cast<uint16_t>(in[p] | (in[p + 1] << 8));  // NOLINT
    p += 2;
    return v;
  }

  std::array<AuditEntry, N> entries_{};
  std::size_t next_ = 0;
  std::size_t count_ = 0;
};

}  // namespace atrea::policy
