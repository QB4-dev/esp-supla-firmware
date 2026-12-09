idf_component_register(SRCS "relay.c" "thermometer.c" "hvac-controller.c" "hvac-source.c"
                    INCLUDE_DIRS include
                    REQUIRES esp_timer)