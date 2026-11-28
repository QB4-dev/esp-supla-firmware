idf_component_register(
    SRC_DIRS "."
    INCLUDE_DIRS "."
    REQUIRES bsp button
    PRIV_REQUIRES basic supla-indicators supla-sensors supla-outputs relay-gpio
                   thermometer-dht thermometer-link
)
