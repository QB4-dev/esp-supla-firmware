# Build relay, thermometer, and HVAC controller APIs from the component root.
COMPONENT_SRCDIRS := .
COMPONENT_ADD_INCLUDEDIRS := include

ifdef CONFIG_IDF_TARGET_ESP8266
COMPONENT_DEPENDS += esp8266
else
COMPONENT_DEPENDS += esp_timer
COMPONENT_DEPENDS += driver
endif
