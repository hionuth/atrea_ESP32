# SPDX-License-Identifier: Apache-2.0
#
# Portable Modbus TCP client over BSD sockets: POSIX on the host, lwIP in ESP-IDF.
set(ATREA_TRANSPORT_SRCS "src/modbus_tcp_client.cpp")

if(ESP_PLATFORM)
    idf_component_register(SRCS ${ATREA_TRANSPORT_SRCS} INCLUDE_DIRS "include" REQUIRES core lwip vfs)
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
else()
    add_library(atrea_transport STATIC ${ATREA_TRANSPORT_SRCS})
    target_include_directories(atrea_transport PUBLIC include)
    target_link_libraries(atrea_transport PUBLIC atrea_core)
    target_compile_options(atrea_transport PRIVATE -Wall -Wextra -Wpedantic -Werror -fno-exceptions)
endif()
