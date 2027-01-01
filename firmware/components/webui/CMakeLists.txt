# SPDX-License-Identifier: Apache-2.0
#
# Embedded web app. generated/assets.cpp comes from `node web/scripts/embed.mjs` after
# `npm run build`; without it a placeholder page is embedded (e.g. CodeQL, quick local builds).
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/generated/assets.cpp")
    set(ATREA_WEBUI_ASSETS "generated/assets.cpp")
else()
    set(ATREA_WEBUI_ASSETS "src/placeholder_assets.cpp")
    message(STATUS "webui: no generated/assets.cpp, embedding the placeholder page")
endif()
set(ATREA_WEBUI_SRCS "src/find_asset.cpp" "${ATREA_WEBUI_ASSETS}")

if(ESP_PLATFORM)
    idf_component_register(SRCS ${ATREA_WEBUI_SRCS} INCLUDE_DIRS "include")
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
else()
    add_library(atrea_webui STATIC ${ATREA_WEBUI_SRCS})
    target_include_directories(atrea_webui PUBLIC include)
    target_compile_features(atrea_webui PUBLIC cxx_std_17)
    target_compile_options(atrea_webui PRIVATE -Wall -Wextra -Werror -fno-exceptions)
endif()
