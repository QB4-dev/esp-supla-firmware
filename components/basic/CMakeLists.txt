idf_component_register(SRCS "relay.c" "thermometer.c" "hvac-controller.c" "led.c" "input.c" "rgbw.c" "rollershutter.c" "cct.c"
                    INCLUDE_DIRS include
                    REQUIRES driver esp_timer)