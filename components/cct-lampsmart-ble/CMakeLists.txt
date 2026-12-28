idf_component_register(
    SRCS "cct-lampsmart-ble.c" "esp-lampsmart-ble/src/lampsmart_ble.c"
    INCLUDE_DIRS include
    PRIV_INCLUDE_DIRS esp-lampsmart-ble/include
    REQUIRES basic freertos
    PRIV_REQUIRES bt mbedtls lwip
)
