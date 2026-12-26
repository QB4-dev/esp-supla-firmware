#ifndef THERMOMETER_DS3231_H_
#define THERMOMETER_DS3231_H_

#include "thermometer.h"
#include <i2cdev.h>
#include <time.h>

/** Clock operations share the board's device descriptor with the thermometer. */
esp_err_t rtc_ds3231_init(i2c_dev_t *device, i2c_port_t port, gpio_num_t sda, gpio_num_t scl);
esp_err_t rtc_ds3231_get_time(i2c_dev_t *device, struct tm *time);
esp_err_t rtc_ds3231_set_time(i2c_dev_t *device, struct tm *time);

/**
 * @brief DS3231-backed thermometer with the latest temperature sample.
 */
typedef struct thermometer_ds3231 {
    thermometer_t thermometer;
    i2c_dev_t    *i2c_dev;     // initialized I2C device handle
    int8_t        temp_offset; // Degrees Celsius added to each raw temperature reading
} thermometer_ds3231_t;

/**
 * @brief Initialize a DS3231 sensor and its generic thermometer interface.
 *
 * @param sensor Caller-owned DS3231 thermometer storage.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t thermometer_ds3231_init(thermometer_ds3231_t *sensor);

/**
 * @brief Deinitialize the generic thermometer interface.
 *
 * @param sensor Initialized DS3231 thermometer.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t thermometer_ds3231_deinit(thermometer_ds3231_t *sensor);

#endif /* THERMOMETER_DS3231_H_ */
