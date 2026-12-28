idf_component_register(SRCS "thermometer-ds3231.c" "ds3231/ds3231.c"
                    PRIV_INCLUDE_DIRS ds3231
                    INCLUDE_DIRS include
                    REQUIRES basic i2cdev driver
                    PRIV_REQUIRES esp_idf_lib_helpers log)
