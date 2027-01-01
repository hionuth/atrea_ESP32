# SPDX-License-Identifier: Apache-2.0
idf_component_register(
    SRCS "main.cpp"
    INCLUDE_DIRS "."
    REQUIRES core platform esp_app_format esp_timer
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
