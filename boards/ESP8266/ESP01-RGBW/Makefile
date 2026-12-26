PROJECT_NAME := "ESP01-RGBW"

EXTRA_COMPONENT_DIRS += $(abspath brd)
EXTRA_COMPONENT_DIRS += $(abspath ../../../components)

COMPONENT_DIRS := $(abspath ../../../main) ${IDF_PATH}/components ${EXTRA_COMPONENT_DIRS} 

include $(IDF_PATH)/make/project.mk

ifdef CONFIG_BSP_ESP01_RGBW_v1_0
	PROJECT_NAME := "ESP01_RGBW-v1.0"
endif

