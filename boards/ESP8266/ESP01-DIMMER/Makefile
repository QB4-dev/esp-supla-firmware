#
# This is a project Makefile. It is assumed the directory this Makefile resides in is a
# project subdirectory.
#

PROJECT_NAME := "ESP01-DIMMER"

EXTRA_COMPONENT_DIRS += $(abspath brd)
EXTRA_COMPONENT_DIRS += $(abspath ../../../components)

COMPONENT_DIRS := $(abspath ../../../main) ${IDF_PATH}/components ${EXTRA_COMPONENT_DIRS} 

include $(IDF_PATH)/make/project.mk

ifdef CONFIG_BSP_ESP01_DIMMER_v1_0
	PROJECT_NAME := "ESP01_DIMMER-v1.0"
endif

ifdef CONFIG_BSP_ESP01_DIMMER_v1_1
	PROJECT_NAME := "ESP01_DIMMER-v1.1"
endif

ifdef CONFIG_BSP_ESP01_DIMMER_v1_2
	PROJECT_NAME := "ESP01_DIMMER-v1.2"
endif
