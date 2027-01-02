# SPDX-License-Identifier: Apache-2.0
#
# Portable web API: accounts, sessions, brute-force protection, JSON, routing.
set(ATREA_WEBAPI_SRCS "src/api.cpp" "src/auth.cpp" "src/control_api.cpp" "src/json.cpp" "src/ota.cpp" "src/schedule_api.cpp" "src/settings_api.cpp"
    "src/setup.cpp")

if(ESP_PLATFORM)
    idf_component_register(SRCS ${ATREA_WEBAPI_SRCS} INCLUDE_DIRS "include"
                           REQUIRES core crypto PRIV_REQUIRES json)
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
else()
    add_library(atrea_webapi STATIC ${ATREA_WEBAPI_SRCS})
    target_include_directories(atrea_webapi PUBLIC include)
    target_link_libraries(atrea_webapi PUBLIC atrea_core atrea_crypto PRIVATE cjson)
    target_compile_options(atrea_webapi PRIVATE -Wall -Wextra -Wpedantic -Werror -fno-exceptions)
endif()
