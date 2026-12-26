file(GLOB srcs "*.c")

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "include"
    REQUIRES basic esp-libsupla esp_timer freertos log
)
