idf_component_register(SRCS "hvac-source-rx.c"
                    INCLUDE_DIRS include
                    REQUIRES basic esp_timer freertos lwip hvac-source-protocol)
