// SPDX-License-Identifier: Apache-2.0
#pragma once

namespace atrea::platform {

/// Sets the time zone and starts SNTP. Schedules (M6) only act once the time is synced.
void startTimeSync(const char* posixTimezone);

[[nodiscard]] bool timeSynced();

}  // namespace atrea::platform
