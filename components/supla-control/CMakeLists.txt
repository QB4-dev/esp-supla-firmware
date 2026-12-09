file(GLOB srcs "*.c")

if(CONFIG_IDF_TARGET_ESP8266)
    list(REMOVE_ITEM srcs "${CMAKE_CURRENT_SOURCE_DIR}/lampsmart-ble-channel.c")
endif()

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    REQUIRES basic hvac-source-relay hvac-source-tx hvac-source-rx hvac-source-protocol esp-libsupla supla-sensors driver esp_timer freertos pca9632 esp-tuya-mcu esp-lampsmart-ble
)
