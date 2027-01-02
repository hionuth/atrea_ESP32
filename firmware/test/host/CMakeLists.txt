# SPDX-License-Identifier: Apache-2.0
#
# Host unit tests for the portable core (components/core).
#   cmake -S firmware/test/host -B build/host -G Ninja && cmake --build build/host && ctest --test-dir build/host
cmake_minimum_required(VERSION 3.20)
project(atrea_host_tests LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ATREA_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" ON)
option(ATREA_COVERAGE "Build with gcov coverage instrumentation" OFF)

if(ATREA_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()
if(ATREA_COVERAGE)
    add_compile_options(--coverage -O0)
    add_link_options(--coverage)
endif()

include(FetchContent)
FetchContent_Declare(
    googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.18.0.tar.gz
    URL_HASH SHA256=6e3191c1455468b3fc35a417fb565c1c5071aee1b7e7f85e30cf48a98d37d8b5
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# Same versions as ESP-IDF 5.5.7 bundles, so host tests exercise the libraries that ship.
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    mbedtls
    URL https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-3.6.8/mbedtls-3.6.8.tar.bz2
    URL_HASH SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(mbedtls)

FetchContent_Declare(
    cjson
    URL https://github.com/DaveGamble/cJSON/archive/refs/tags/v1.7.19.tar.gz
    URL_HASH SHA256=7fa616e3046edfa7a28a32d5f9eacfd23f92900fe1f8ccd988c1662f30454562
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR do-not-add  # only download; built below as a plain library
)
FetchContent_MakeAvailable(cjson)
add_library(cjson STATIC ${cjson_SOURCE_DIR}/cJSON.c)
target_include_directories(cjson PUBLIC ${cjson_SOURCE_DIR})

add_subdirectory(../../components/core core)
add_subdirectory(../../components/transport transport)
add_subdirectory(../../components/crypto crypto)
add_subdirectory(../../components/webapi webapi)
add_subdirectory(../../components/webui webui)

enable_testing()
include(GoogleTest)

add_executable(core_tests
    app/health_test.cpp
    app/unit_monitor_test.cpp
    diag/log_ring_test.cpp
    model/clock_drift_test.cpp
    model/unit_state_test.cpp
    modbus/codec_test.cpp
    poll/planner_test.cpp
    policy/audit_log_test.cpp
    policy/control_job_test.cpp
    policy/override_tracker_test.cpp
    policy/write_policy_test.cpp
    rd5/alarms_test.cpp
    rd5/registers_test.cpp
    rd5/temperature_test.cpp
    schedule/program_test.cpp
    schedule/unit_scheduler_test.cpp
)
target_link_libraries(core_tests PRIVATE atrea_core GTest::gtest_main)
target_compile_options(core_tests PRIVATE -Wall -Wextra -Werror)
gtest_discover_tests(core_tests)

add_executable(webapi_tests
    webapi/api_test.cpp
    webapi/control_api_test.cpp
    webapi/auth_test.cpp
    webapi/crypto_test.cpp
    webapi/json_test.cpp
    webapi/ota_test.cpp
    webapi/settings_test.cpp
    webapi/schedule_api_test.cpp
    webapi/setup_test.cpp
    webapi/webui_test.cpp
    webapi/x509_test.cpp
)
target_link_libraries(webapi_tests PRIVATE atrea_webapi atrea_crypto atrea_webui cjson
                      MbedTLS::mbedx509 MbedTLS::mbedcrypto GTest::gtest_main)
target_compile_options(webapi_tests PRIVATE -Wall -Wextra -Werror)
gtest_discover_tests(webapi_tests)

# End-to-end against tools/rd5-sim. Skipped unless ATREA_SIM_PORT is set (CI starts the simulator).
add_executable(sim_integration_tests integration/sim_integration_test.cpp)
target_link_libraries(sim_integration_tests PRIVATE atrea_core atrea_transport GTest::gtest_main)
target_compile_options(sim_integration_tests PRIVATE -Wall -Wextra -Werror)
gtest_discover_tests(sim_integration_tests)
