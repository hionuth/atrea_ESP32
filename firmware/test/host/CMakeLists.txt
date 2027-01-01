# SPDX-License-Identifier: Apache-2.0
#
# Host unit tests for the portable core (components/core).
#   cmake -S firmware/test/host -B build/host -G Ninja && cmake --build build/host && ctest --test-dir build/host
cmake_minimum_required(VERSION 3.20)
project(atrea_host_tests LANGUAGES CXX)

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

add_subdirectory(../../components/core core)
add_subdirectory(../../components/transport transport)

enable_testing()
include(GoogleTest)

add_executable(core_tests
    app/health_test.cpp
    app/unit_monitor_test.cpp
    model/unit_state_test.cpp
    modbus/codec_test.cpp
    poll/planner_test.cpp
    rd5/alarms_test.cpp
    rd5/registers_test.cpp
    rd5/temperature_test.cpp
)
target_link_libraries(core_tests PRIVATE atrea_core GTest::gtest_main)
target_compile_options(core_tests PRIVATE -Wall -Wextra -Werror)
gtest_discover_tests(core_tests)

# End-to-end against tools/rd5-sim. Skipped unless ATREA_SIM_PORT is set (CI starts the simulator).
add_executable(sim_integration_tests integration/sim_integration_test.cpp)
target_link_libraries(sim_integration_tests PRIVATE atrea_core atrea_transport GTest::gtest_main)
target_compile_options(sim_integration_tests PRIVATE -Wall -Wextra -Werror)
gtest_discover_tests(sim_integration_tests)
