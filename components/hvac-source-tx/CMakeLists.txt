idf_component_register(SRCS "hvac-source-tx.c"
                    INCLUDE_DIRS include
                    REQUIRES basic esp_timer freertos lwip hvac-source-protocol)
