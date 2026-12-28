idf_component_register(SRCS "thermometer-dht.c" "dht/dht.c"
                    PRIV_INCLUDE_DIRS dht
                    INCLUDE_DIRS include
                    REQUIRES basic driver
                    PRIV_REQUIRES esp_idf_lib_helpers freertos log)
