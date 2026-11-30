idf_component_register(SRCS "thermometer-link.c"
                    INCLUDE_DIRS include
                    REQUIRES basic esp_http_client json mbedtls freertos)
