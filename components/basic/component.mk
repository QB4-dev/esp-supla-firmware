# Build the relay implementation from the component root and export its public header.
COMPONENT_SRCDIRS := .
COMPONENT_ADD_INCLUDEDIRS := include
COMPONENT_DEPENDS += dht esp_http_client json mbedtls
