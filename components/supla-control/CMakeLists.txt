file(GLOB srcs "*.c")

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    REQUIRES basic hvac-source-tx hvac-source-rx hvac-source-protocol esp-libsupla supla-sensors driver esp_timer freertos
)
