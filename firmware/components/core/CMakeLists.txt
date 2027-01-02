# SPDX-License-Identifier: Apache-2.0
#
# Portable core: no ESP-IDF includes allowed. Built as an ESP-IDF component
# for the firmware, and as a plain static library for host tests.

set(ATREA_CORE_SRCS
    "src/app/health.cpp"
    "src/app/unit_monitor.cpp"
    "src/modbus/codec.cpp"
    "src/model/clock_drift.cpp"
    "src/model/unit_state.cpp"
    "src/poll/batches.cpp"
    "src/poll/planner.cpp"
    "src/policy/control_job.cpp"
    "src/policy/override_tracker.cpp"
    "src/policy/write_policy.cpp"
    "src/rd5/alarms.cpp"
    "src/rd5/registers.cpp"
    "src/rd5/temperature.cpp"
    "src/schedule/program.cpp"
    "src/schedule/unit_scheduler.cpp"
)

if(ESP_PLATFORM)
    idf_component_register(SRCS ${ATREA_CORE_SRCS} INCLUDE_DIRS "include")
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
else()
    add_library(atrea_core STATIC ${ATREA_CORE_SRCS})
    target_include_directories(atrea_core PUBLIC include)
    target_compile_features(atrea_core PUBLIC cxx_std_17)
    target_compile_options(atrea_core PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Werror -fno-exceptions)
endif()
