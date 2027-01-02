# SPDX-License-Identifier: Apache-2.0
#
# ESP32 platform layer: configuration (NVS), Wi-Fi, time, status LED, button, unit tasks.
idf_component_register(
    SRCS
        "src/auth_store.cpp"
        "src/button.cpp"
        "src/config_store.cpp"
        "src/control_service.cpp"
        "src/diagnostics.cpp"
        "src/ota_update.cpp"
        "src/schedule_service.cpp"
        "src/state_store.cpp"
        "src/status_led.cpp"
        "src/time_sync.cpp"
        "src/tls_identity.cpp"
        "src/unit_task.cpp"
        "src/web_server.cpp"
        "src/wifi.cpp"
    INCLUDE_DIRS "include"
    REQUIRES core transport webapi webui esp_http_server
    PRIV_REQUIRES nvs_flash esp_wifi esp_netif esp_event esp_timer esp_driver_gpio led_strip
                  esp_https_server app_update espcoredump spi_flash mbedtls mdns esp_app_format lwip crypto esp_hw_support
)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
