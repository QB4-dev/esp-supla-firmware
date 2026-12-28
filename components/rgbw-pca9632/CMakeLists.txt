idf_component_register(SRCS "rgbw-pca9632.c" "pca9632/pca9632.c"
                       PRIV_INCLUDE_DIRS pca9632
                       INCLUDE_DIRS include
                       REQUIRES basic i2cdev
                       PRIV_REQUIRES esp_idf_lib_helpers log)
