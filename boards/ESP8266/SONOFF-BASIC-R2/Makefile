#
# This is a project Makefile. It is assumed the directory this Makefile resides in is a
# project subdirectory.
#

PROJECT_NAME := "SONOFF_BASICR2"

EXTRA_COMPONENT_DIRS += $(abspath brd)
EXTRA_COMPONENT_DIRS += $(abspath ../../../components)

COMPONENT_DIRS := $(abspath ../../../main) ${IDF_PATH}/components ${EXTRA_COMPONENT_DIRS} 

include $(IDF_PATH)/make/project.mk

ifdef CONFIG_BSP_SONOFF_BASICR2_v1_3
	PROJECT_NAME := "SONOFF_BASICR2-v1.3"
endif

