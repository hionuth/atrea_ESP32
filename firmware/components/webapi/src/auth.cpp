// SPDX-License-Identifier: Apache-2.0
#include "atrea/webapi/auth.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace atrea::webapi {
namespace {

// Common passwords of at least kMinPasswordLength characters (compared case-insensitively).
constexpr std::array<std::string_view, 24> kCommonPasswords{
    "123456789012",  "1234567890123", "12345678901234", "123123123123",     "123456123456",
    "111111111111",  "000000000000",  "password1234",   "passwordpassword", "password123456",
    "qwertyuiopas",  "qwerty123456",  "1q2w3e4r5t6y",   "1qaz2wsx3edc",     "iloveyou1234",
    "administrator", "welcome12345",  "letmein12345",   "changeme1234",     "abcdefghijkl",
    "abc123abc123",  "atreaatrea12",  "ventilation1",   "duplexduplex"};

bool equalsIgnoreCase(std::string_view a, std::string_view b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
           return std::tolower(static_cast<unsigned char>(x)) ==
                  std::tolower(static_cast<unsigned char>(y));
         });
}

bool allSameCharacter(std::string_view s) {
  return !s.empty() && std::all_of(s.begin(), s.end(), [&s](char c) { return c == s.front(); });
}

uint8_t hexNibble(char c, bool& ok) {
  if (c >= '0' && c <= '9') {
    return static_cast<uint8_t>(c - '0');
  }
  if (c >= 'a' && c <= 'f') {
    return static_cast<uint8_t>(c - 'a' + 10);
  }
  ok = false;
  return 0;
}

// Token hex -> SHA-256 of its bytes; nullopt if malformed.
std::optional<crypto::Sha256Digest> hashToken(std::string_view token) {
  if (token.size() != kSessionTokenHexLength) {
    return std::nullopt;
  }
  std::array<uint8_t, kSessionTokenHexLength / 2> raw{};
  bool ok = true;
  for (std::size_t i = 0; i < raw.size(); ++i) {
    raw.at(i) =
        static_cast<uint8_t>((hexNibble(token[2 * i], ok) << 4U) | hexNibble(token[2 * i + 1], ok));
  }
  if (!ok) {
    return std::nullopt;
  }
  return crypto::sha256(raw.data(), raw.size());
}

template <std::size_t N>
void copyName(std::array<char, N>& out, std::string_view name) {
  out.fill('\0');
  std::memcpy(out.data(), name.data(), std::min(name.size(), N - 1));
}

int32_t since(uint32_t now, uint32_t then) { return static_cast<int32_t>(now - then); }

// Byte view of text for hashing (the usual way to hand chars to byte-oriented crypto).
const uint8_t* bytes(std::string_view s) {
  return reinterpret_cast<const uint8_t*>(  // NOLINT(cppcoreguidelines-pro-type-reinterpret-cast)
      s.data());
}

}  // namespace

const char* toString(Role role) { return role == Role::kAdmin ? "admin" : "viewer"; }

std::optional<Role> roleFromString(std::string_view text) {
  if (text == "admin") {
    return Role::kAdmin;
  }
  if (text == "viewer") {
    return Role::kViewer;
  }
  return std::nullopt;
}

// ----- passwords -----------------------------------------------------------------------------

bool validUsername(std::string_view username) {
  return !username.empty() && username.size() <= kMaxUsernameLength &&
         std::all_of(username.begin(), username.end(), [](char c) {
           return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '.' || c == '_' ||
                  c == '-';
         });
}

PasswordProblem checkPasswordPolicy(std::string_view username, std::string_view password) {
  if (password.size() < kMinPasswordLength) {
    return PasswordProblem::kTooShort;
  }
  if (password.size() > kMaxPasswordLength) {
    return PasswordProblem::kTooLong;
  }
  if (equalsIgnoreCase(password, username)) {
    return PasswordProblem::kSameAsUsername;
  }
  if (allSameCharacter(password) ||
      std::any_of(kCommonPasswords.begin(), kCommonPasswords.end(),
                  [password](std::string_view c) { return equalsIgnoreCase(password, c); })) {
    return PasswordProblem::kCommon;
  }
  return PasswordProblem::kNone;
}

const char* toString(PasswordProblem problem) {
  switch (problem) {
    case PasswordProblem::kNone:
      return "ok";
    case PasswordProblem::kTooShort:
      return "password must have at least 12 characters";
    case PasswordProblem::kTooLong:
      return "password must have at most 64 characters";
    case PasswordProblem::kSameAsUsername:
      return "password must differ from the username";
    case PasswordProblem::kCommon:
      return "password is too common";
  }
  return "invalid password";
}

std::optional<PasswordHash> hashPassword(std::string_view password, uint32_t iterations) {
  PasswordHash h;
  h.iterations = iterations;
  crypto::randomBytes(h.salt.data(), h.salt.size());
  if (!crypto::pbkdf2Sha256(bytes(password), password.size(), h.salt.data(), h.salt.size(),
                            iterations, h.hash.data(), h.hash.size())) {
    return std::nullopt;
  }
  return h;
}

bool verifyPassword(std::string_view password, const PasswordHash& stored) {
  crypto::Sha256Digest candidate{};
  if (stored.iterations == 0 ||
      !crypto::pbkdf2Sha256(bytes(password), password.size(), stored.salt.data(),
                            stored.salt.size(), stored.iterations, candidate.data(),
                            candidate.size())) {
    return false;
  }
  return crypto::constantTimeEqual(candidate.data(), stored.hash.data(), candidate.size());
}

// ----- users -------------------------------------------------------------------------------

UserStore::Result UserStore::add(std::string_view name, std::string_view password, Role role,
                                 uint32_t iterations) {
  if (!validUsername(name)) {
    return Result::kInvalidName;
  }
  if (checkPasswordPolicy(name, password) != PasswordProblem::kNone) {
    return Result::kWeakPassword;
  }
  if (find(name) != nullptr) {
    return Result::kExists;
  }
  if (count_ >= kMaxUsers) {
    return Result::kFull;
  }
  const auto hash = hashPassword(password, iterations);
  if (!hash) {
    return Result::kHashFailed;
  }
  User& u = users_.at(count_++);
  copyName(u.name, name);
  u.role = role;
  u.password = *hash;
  return Result::kOk;
}

UserStore::Result UserStore::remove(std::string_view name) {
  for (std::size_t i = 0; i < count_; ++i) {
    if (users_.at(i).nameView() == name) {
      for (std::size_t j = i + 1; j < count_; ++j) {
        users_.at(j - 1) = users_.at(j);
      }
      users_.at(--count_) = User{};
      return Result::kOk;
    }
  }
  return Result::kNotFound;
}

UserStore::Result UserStore::setPassword(std::string_view name, std::string_view password,
                                         uint32_t iterations) {
  for (std::size_t i = 0; i < count_; ++i) {
    User& u = users_.at(i);
    if (u.nameView() != name) {
      continue;
    }
    if (checkPasswordPolicy(name, password) != PasswordProblem::kNone) {
      return Result::kWeakPassword;
    }
    const auto hash = hashPassword(password, iterations);
    if (!hash) {
      return Result::kHashFailed;
    }
    u.password = *hash;
    return Result::kOk;
  }
  return Result::kNotFound;
}

std::size_t UserStore::adminCount() const {
  std::size_t n = 0;
  for (std::size_t i = 0; i < count_; ++i) {
    n += users_.at(i).role == Role::kAdmin ? 1U : 0U;
  }
  return n;
}

const User* UserStore::find(std::string_view name) const {
  for (std::size_t i = 0; i < count_; ++i) {
    if (users_.at(i).nameView() == name) {
      return &users_.at(i);
    }
  }
  return nullptr;
}

std::size_t UserStore::serialize(uint8_t* out, std::size_t capacity) const {
  constexpr std::size_t kRecord = 32 + 1 + 16 + 4 + 32;
  const std::size_t needed = 2 + count_ * kRecord;
  if (out == nullptr || capacity < needed) {
    return 0;
  }
  out[0] = 1;  // format version
  out[1] = static_cast<uint8_t>(count_);
  uint8_t* p = out + 2;
  for (std::size_t i = 0; i < count_; ++i) {
    const User& u = users_.at(i);
    std::memcpy(p, u.name.data(), 32);
    p[32] = static_cast<uint8_t>(u.role);
    std::memcpy(p + 33, u.password.salt.data(), 16);
    for (int b = 0; b < 4; ++b) {
      p[49 + b] = static_cast<uint8_t>(u.password.iterations >> (8U * static_cast<unsigned>(b)));
    }
    std::memcpy(p + 53, u.password.hash.data(), 32);
    p += kRecord;
  }
  return needed;
}

bool UserStore::deserialize(const uint8_t* data, std::size_t size) {
  constexpr std::size_t kRecord = 32 + 1 + 16 + 4 + 32;
  if (data == nullptr || size < 2 || data[0] != 1 || data[1] > kMaxUsers ||
      size != 2 + static_cast<std::size_t>(data[1]) * kRecord) {
    return false;
  }
  std::array<User, kMaxUsers> users{};
  const uint8_t* p = data + 2;
  for (std::size_t i = 0; i < data[1]; ++i, p += kRecord) {
    User& u = users.at(i);
    std::memcpy(u.name.data(), p, 32);
    u.name.back() = '\0';
    if (!validUsername(u.nameView()) || p[32] > 1) {
      return false;
    }
    u.role = static_cast<Role>(p[32]);
    std::memcpy(u.password.salt.data(), p + 33, 16);
    u.password.iterations = 0;
    for (int b = 0; b < 4; ++b) {
      u.password.iterations |= static_cast<uint32_t>(p[49 + b]) << (8U * static_cast<unsigned>(b));
    }
    std::memcpy(u.password.hash.data(), p + 53, 32);
    if (u.password.iterations == 0) {
      return false;
    }
  }
  users_ = users;
  count_ = data[1];
  return true;
}

// ----- sessions ----------------------------------------------------------------------------

bool SessionManager::expired(const Slot& s, uint32_t nowS) {
  return since(nowS, s.lastSeenS) >= static_cast<int32_t>(kSessionIdleS) ||
         since(nowS, s.createdS) >= static_cast<int32_t>(kSessionAbsoluteS);
}

SessionToken SessionManager::create(std::string_view user, Role role, uint32_t nowS) {
  std::array<uint8_t, kSessionTokenHexLength / 2> raw{};
  crypto::randomBytes(raw.data(), raw.size());
  SessionToken token{};
  constexpr std::string_view kHex = "0123456789abcdef";
  for (std::size_t j = 0; j < kSessionTokenHexLength; j += 2) {  // 2 hex digits per byte
    const uint8_t b = raw.at(j / 2);
    token.at(j) = kHex[b >> 4U];
    token.at(j + 1) = kHex[b & 0x0FU];
  }
  // Reuse an expired or free slot, otherwise evict the oldest session.
  auto* free = std::find_if(slots_.begin(), slots_.end(),
                            [nowS](const Slot& s) { return !s.used || expired(s, nowS); });
  Slot* target = free != slots_.end() ? free : nullptr;
  if (target == nullptr) {
    target = &*std::min_element(slots_.begin(), slots_.end(), [](const Slot& a, const Slot& b) {
      return a.createdS < b.createdS;
    });
  }
  target->used = true;
  target->tokenHash = crypto::sha256(raw.data(), raw.size());
  copyName(target->info.user, user);
  target->info.role = role;
  target->createdS = nowS;
  target->lastSeenS = nowS;
  return token;
}

SessionManager::Slot* SessionManager::findSlot(std::string_view token) {
  const auto hash = hashToken(token);
  if (!hash) {
    return nullptr;
  }
  for (auto& s : slots_) {
    if (s.used && crypto::constantTimeEqual(s.tokenHash.data(), hash->data(), hash->size())) {
      return &s;
    }
  }
  return nullptr;
}

std::optional<SessionInfo> SessionManager::validate(std::string_view token, uint32_t nowS) {
  Slot* s = findSlot(token);
  if (s == nullptr) {
    return std::nullopt;
  }
  if (expired(*s, nowS)) {
    s->used = false;
    return std::nullopt;
  }
  s->lastSeenS = nowS;
  return s->info;
}

void SessionManager::revoke(std::string_view token) {
  if (Slot* s = findSlot(token)) {
    s->used = false;
  }
}

void SessionManager::revokeUser(std::string_view user) {
  for (auto& s : slots_) {
    if (s.used && std::string_view(s.info.user.data()) == user) {
      s.used = false;
    }
  }
}

std::size_t SessionManager::activeCount(uint32_t nowS) const {
  return static_cast<std::size_t>(std::count_if(
      slots_.begin(), slots_.end(), [nowS](const Slot& s) { return s.used && !expired(s, nowS); }));
}

// ----- throttle ----------------------------------------------------------------------------

const LoginThrottle::Entry* LoginThrottle::find(uint32_t address) const {
  const auto* const it = std::find_if(entries_.begin(), entries_.end(), [address](const Entry& e) {
    return e.used && e.address == address;
  });
  return it != entries_.end() ? it : nullptr;
}

uint32_t LoginThrottle::retryAfter(uint32_t address, uint32_t nowS) const {
  uint32_t wait = 0;
  if (globalFailures_ >= kGlobalLimit &&
      since(nowS, globalWindowStartS_) < static_cast<int32_t>(kGlobalWindowS)) {
    wait = kGlobalWindowS - static_cast<uint32_t>(since(nowS, globalWindowStartS_));
  }
  const Entry* e = find(address);
  if (e != nullptr && e->failures >= kFreeFailures) {
    const uint32_t exponent = std::min<uint32_t>(e->failures - kFreeFailures, 10U);
    const uint32_t backoff = std::min<uint32_t>(kMaxBackoffS, 1U << exponent);
    const int32_t elapsed = since(nowS, e->lastFailureS);
    if (elapsed < static_cast<int32_t>(backoff)) {
      wait = std::max(wait, backoff - static_cast<uint32_t>(elapsed));
    }
  }
  return wait;
}

void LoginThrottle::recordFailure(uint32_t address, uint32_t nowS) {
  if (since(nowS, globalWindowStartS_) >= static_cast<int32_t>(kGlobalWindowS) ||
      globalFailures_ == 0) {
    globalWindowStartS_ = nowS;
    globalFailures_ = 0;
  }
  ++globalFailures_;
  auto* found = std::find_if(entries_.begin(), entries_.end(),
                             [address](const Entry& e) { return e.used && e.address == address; });
  Entry* target = found != entries_.end() ? found : nullptr;
  if (target == nullptr) {  // new address: take a free entry or the least recent one
    target =
        &*std::min_element(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
          if (a.used != b.used) {
            return !a.used;
          }
          return a.lastFailureS < b.lastFailureS;
        });
    *target = Entry{address, 0, nowS, true};
  }
  ++target->failures;
  target->lastFailureS = nowS;
}

void LoginThrottle::recordSuccess(uint32_t address) {
  std::replace_if(
      entries_.begin(), entries_.end(),
      [address](const Entry& e) { return e.used && e.address == address; }, Entry{});
}

}  // namespace atrea::webapi
