idf_component_register(SRCS "relay.c" "relay-gpio.c" "thermometer.c" "thermometer-dht.c"
                       "thermometer-link.c"
                    INCLUDE_DIRS include
                    REQUIRES driver dht esp_http_client json mbedtls)