idf_component_register(
    SRC_DIRS "."
    INCLUDE_DIRS "."
    REQUIRES bsp button
    PRIV_REQUIRES basic input-gpio supla-inputs supla-control relay-gpio supla-indicators supla-sensors
                   thermometer-dht tm1621
)
