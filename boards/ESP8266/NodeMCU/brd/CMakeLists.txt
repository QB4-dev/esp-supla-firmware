idf_component_register(
    SRC_DIRS "."
    INCLUDE_DIRS "."
    REQUIRES bsp button
    PRIV_REQUIRES basic relay-gpio rollershutter-relay supla-control supla-indicators
)
