idf_component_register(
    SRC_DIRS "."
    INCLUDE_DIRS "."
    REQUIRES bsp button led_strip
    PRIV_REQUIRES basic supla-inputs supla-control relay-gpio supla-indicators
)
