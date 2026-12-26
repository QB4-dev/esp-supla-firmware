idf_component_register(
    SRC_DIRS "."
    INCLUDE_DIRS "."
    REQUIRES bsp button
    PRIV_REQUIRES basic input-gpio relay-gpio cct-lampsmart-ble supla-inputs supla-control supla-indicators
)
