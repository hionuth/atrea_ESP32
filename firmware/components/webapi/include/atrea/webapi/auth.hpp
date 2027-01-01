// SPDX-License-Identifier: Apache-2.0
//
// Local accounts, sessions and brute-force protection (docs/07-security.md, ADR-0008).
// Time is passed in as seconds from a monotonic clock (uptime); nothing here reads a clock.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "atrea/crypto/crypto.hpp"

namespace atrea::webapi {

enum class Role : uint8_t { kViewer = 0, kAdmin = 1 };
[[nodiscard]] const char* toString(Role role);

// ----- passwords ---------------------------------------------------------------------------

inline constexpr std::size_t kMinPasswordLength = 12;
inline constexpr std::size_t kMaxPasswordLength = 64;
inline constexpr std::size_t kMaxUsernameLength = 31;

enum class PasswordProblem : uint8_t {
  kNone,
  kTooShort,
  kTooLong,
  kSameAsUsername,
  kCommon,
};
[[nodiscard]] PasswordProblem checkPasswordPolicy(std::string_view username,
                                                  std::string_view password);
[[nodiscard]] const char* toString(PasswordProblem problem);
[[nodiscard]] std::optional<Role> roleFromString(std::string_view text);

[[nodiscard]] bool validUsername(std::string_view username);

struct PasswordHash {
  std::array<uint8_t, 16> salt{};
  uint32_t iterations = 0;
  crypto::Sha256Digest hash{};
};

[[nodiscard]] std::optional<PasswordHash> hashPassword(std::string_view password,
                                                       uint32_t iterations);
[[nodiscard]] bool verifyPassword(std::string_view password, const PasswordHash& stored);

// ----- users -------------------------------------------------------------------------------

struct User {
  std::array<char, kMaxUsernameLength + 1> name{};
  Role role = Role::kViewer;
  PasswordHash password;
  [[nodiscard]] std::string_view nameView() const { return name.data(); }
};

inline constexpr std::size_t kMaxUsers = 4;

class UserStore {
 public:
  enum class Result : uint8_t {
    kOk,
    kInvalidName,
    kWeakPassword,
    kExists,
    kFull,
    kHashFailed,
    kNotFound,
  };

  Result add(std::string_view name, std::string_view password, Role role, uint32_t iterations);
  /// Removes a user. kNotFound if there is none by that name.
  Result remove(std::string_view name);
  /// Replaces a user's password (the policy applies). The iteration count stays the store's.
  Result setPassword(std::string_view name, std::string_view password, uint32_t iterations);
  [[nodiscard]] const User* find(std::string_view name) const;
  /// The i-th user, in the order they were added (i < size()).
  [[nodiscard]] const User& at(std::size_t i) const { return users_.at(i); }
  [[nodiscard]] std::size_t adminCount() const;
  [[nodiscard]] std::size_t size() const { return count_; }
  [[nodiscard]] bool empty() const { return count_ == 0; }
  /// Iteration count for dummy verifications, so unknown usernames take as long as real ones.
  [[nodiscard]] uint32_t iterationsHint() const {
    return count_ > 0 ? users_.front().password.iterations : kDefaultIterations;
  }
  static constexpr uint32_t kDefaultIterations = 4000;

  /// Binary form for NVS (versioned). Returns bytes written, or 0 if `capacity` is too small.
  std::size_t serialize(uint8_t* out, std::size_t capacity) const;
  /// Replaces the store with a serialized form. Returns false (store unchanged) if invalid.
  bool deserialize(const uint8_t* data, std::size_t size);
  static constexpr std::size_t kSerializedMax = 2 + kMaxUsers * (32 + 1 + 16 + 4 + 32);

 private:
  std::array<User, kMaxUsers> users_{};
  std::size_t count_ = 0;
};

// ----- sessions ----------------------------------------------------------------------------

inline constexpr std::size_t kSessionTokenHexLength = 64;  // 32 random bytes
inline constexpr std::size_t kMaxSessions = 8;
inline constexpr uint32_t kSessionIdleS = 12U * 3600U;
inline constexpr uint32_t kSessionAbsoluteS = 7U * 24U * 3600U;

using SessionToken = std::array<char, kSessionTokenHexLength + 1>;

struct SessionInfo {
  std::array<char, kMaxUsernameLength + 1> user{};
  Role role = Role::kViewer;
};

class SessionManager {
 public:
  /// Creates a session and returns its token (only the token's hash is kept).
  SessionToken create(std::string_view user, Role role, uint32_t nowS);
  /// Validates a token and refreshes its idle timer.
  [[nodiscard]] std::optional<SessionInfo> validate(std::string_view token, uint32_t nowS);
  void revoke(std::string_view token);
  void revokeUser(std::string_view user);
  [[nodiscard]] std::size_t activeCount(uint32_t nowS) const;

 private:
  struct Slot {
    bool used = false;
    crypto::Sha256Digest tokenHash{};
    SessionInfo info;
    uint32_t createdS = 0;
    uint32_t lastSeenS = 0;
  };
  [[nodiscard]] static bool expired(const Slot& s, uint32_t nowS);
  Slot* findSlot(std::string_view token);
  std::array<Slot, kMaxSessions> slots_{};
};

// ----- brute-force protection --------------------------------------------------------------

class LoginThrottle {
 public:
  static constexpr uint32_t kFreeFailures = 5;         // per address before backoff starts
  static constexpr uint32_t kMaxBackoffS = 15U * 60U;  // cap per address
  static constexpr uint32_t kGlobalWindowS = 10U * 60U;
  static constexpr uint32_t kGlobalLimit = 20;  // failures from all addresses per window

  /// Seconds the address must wait before trying again (0 = allowed now).
  [[nodiscard]] uint32_t retryAfter(uint32_t address, uint32_t nowS) const;
  void recordFailure(uint32_t address, uint32_t nowS);
  void recordSuccess(uint32_t address);

 private:
  struct Entry {
    uint32_t address = 0;
    uint32_t failures = 0;
    uint32_t lastFailureS = 0;
    bool used = false;
  };
  static constexpr std::size_t kTracked = 16;
  [[nodiscard]] const Entry* find(uint32_t address) const;
  std::array<Entry, kTracked> entries_{};
  uint32_t globalWindowStartS_ = 0;
  uint32_t globalFailures_ = 0;
};

}  // namespace atrea::webapi
