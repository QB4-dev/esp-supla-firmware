idf_component_register(SRCS "relay.c" "thermometer.c" "hvac-controller.c" "led.c"
                    INCLUDE_DIRS include
                    REQUIRES driver esp_timer)