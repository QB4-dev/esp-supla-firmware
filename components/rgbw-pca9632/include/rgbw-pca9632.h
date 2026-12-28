#pragma once

#include <i2cdev.h>
#include <rgbw.h>

/** Routing values are stored in the board's color settings. */
typedef enum {
    RGBW_MAP_RGBW = 0,
    RGBW_MAP_GBRW,
    RGBW_MAP_GRBW,
    RGBW_MAP_GRWB,
    RGBW_MAP_BRGW
} rgbw_mapping_t;

typedef enum { CCT_MAP_WWCC = 0, CCT_MAP_WCWC, CCT_MAP_CWCW, CCT_MAP_CCWW } cct_mapping_t;

typedef struct {
    rgbw_t         light;
    i2c_dev_t     *device;
    rgbw_mapping_t rgbw_map;
    cct_mapping_t  cct_map;
    uint8_t        output;
} rgbw_pca9632_t;

/** Initialize the shared device once, then bind one fixture or four independent dimmers. */
esp_err_t rgbw_pca9632_device_init(i2c_dev_t *device, i2c_port_t port, gpio_num_t sda,
                                   gpio_num_t scl);
esp_err_t rgbw_pca9632_init(rgbw_pca9632_t *led, i2c_dev_t *device, rgbw_mapping_t rgbw_map,
                            cct_mapping_t cct_map);
esp_err_t rgbw_pca9632_dimmer_init(rgbw_pca9632_t *led, i2c_dev_t *device, uint8_t output);
