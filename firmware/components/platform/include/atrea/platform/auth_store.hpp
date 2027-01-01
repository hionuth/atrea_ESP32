// SPDX-License-Identifier: Apache-2.0
//
// Persists accounts in NVS and creates the first admin from the development configuration.
#pragma once

#include "atrea/webapi/auth.hpp"

namespace atrea::platform {

/// Loads accounts; if there are none and a development admin password is configured, creates
/// the admin (only its salted hash is stored). Returns the number of accounts.
std::size_t loadAccounts(webapi::UserStore& users);

/// Stores the accounts in NVS.
bool saveAccounts(const webapi::UserStore& users);

}  // namespace atrea::platform
