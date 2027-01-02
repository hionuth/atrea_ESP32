# SPDX-License-Identifier: Apache-2.0
#
# Thin wrappers over mbedTLS (3.6.8 on both the host and ESP-IDF 5.5.7).
set(ATREA_CRYPTO_SRCS "src/crypto.cpp" "src/x509.cpp")

if(ESP_PLATFORM)
    idf_component_register(SRCS ${ATREA_CRYPTO_SRCS} INCLUDE_DIRS "include"
                           PRIV_REQUIRES mbedtls esp_hw_support)
    target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
else()
    add_library(atrea_crypto STATIC ${ATREA_CRYPTO_SRCS})
    target_include_directories(atrea_crypto PUBLIC include)
    target_link_libraries(atrea_crypto PRIVATE MbedTLS::mbedx509 MbedTLS::mbedcrypto)
    target_compile_features(atrea_crypto PUBLIC cxx_std_17)
    target_compile_options(atrea_crypto PRIVATE -Wall -Wextra -Wpedantic -Werror -fno-exceptions)
endif()
