idf_component_register(
    SRC_DIRS "."
    INCLUDE_DIRS "."
    REQUIRES bsp button
    PRIV_REQUIRES basic supla-inputs supla-control relay-gpio supla-indicators tm1621
)
