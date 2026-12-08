COMPONENT_ADD_INCLUDEDIRS := include
COMPONENT_SRCDIRS := .
COMPONENT_DEPENDS += basic freertos lwip hvac-source-protocol

ifndef CONFIG_IDF_TARGET_ESP8266
COMPONENT_DEPENDS += esp_timer
else
COMPONENT_DEPENDS += esp8266
endif
