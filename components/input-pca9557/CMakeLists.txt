idf_component_register(SRCS "input-pca9557.c" "pca9557/pca9557.c"
                       PRIV_INCLUDE_DIRS pca9557
                       INCLUDE_DIRS include
                       REQUIRES basic i2cdev
                       PRIV_REQUIRES esp_idf_lib_helpers log)
