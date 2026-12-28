if(NOT CONFIG_IDF_TARGET_ESP8266)
    set(MAC_REQUIRES esp_hw_support)
endif()

idf_component_register(
    SRCS "board.c" "device.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_event esp_system nvs-settings esp-libsupla
    PRIV_REQUIRES ${MAC_REQUIRES}
)
