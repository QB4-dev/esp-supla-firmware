file(GLOB srcs "*.c")

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    REQUIRES esp-libsupla driver esp_timer freertos i2cdev log
)
