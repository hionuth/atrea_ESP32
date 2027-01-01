// SPDX-License-Identifier: Apache-2.0
//
// Helpers shared by the API's source files (not part of the component's interface).
#pragma once

#include <cstdint>
#include <string_view>

#include "atrea/webapi/api.hpp"
#include "atrea/webapi/json.hpp"

namespace atrea::webapi::detail {

/// Completes a JSON response, or turns it into a 500 problem if the buffer overflowed.
void finish(Response& res, const JsonWriter& json);

/// RFC 9457 problem response.
void problem(Response& res, int status, std::string_view title, std::string_view detail = {});

/// Sets (or, with an empty token and max age 0, clears) the session cookie.
void setSessionCookie(Response& res, std::string_view token, uint32_t maxAgeS);

}  // namespace atrea::webapi::detail
