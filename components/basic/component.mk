# Build relay, thermometer, and HVAC controller APIs from the component root.
COMPONENT_SRCDIRS := .
COMPONENT_ADD_INCLUDEDIRS := include

ifndef CONFIG_IDF_TARGET_ESP8266
COMPONENT_DEPENDS += esp_timer
endif
COMPONENT_DEPENDS += driver
