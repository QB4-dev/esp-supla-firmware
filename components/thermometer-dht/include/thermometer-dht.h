#ifndef THERMOMETER_DHT_H_
#define THERMOMETER_DHT_H_

#include "thermometer.h"
#include <driver/gpio.h>

/* These values are persisted by the ESP01-USB sensor selector. */
typedef enum {
    THERMOMETER_DHT11 = 0,
    THERMOMETER_AM2301 = 1,
    THERMOMETER_SI7021 = 2,
} thermometer_dht_model_t;

/**
 * @brief DHT-backed thermometer with the latest relative-humidity sample.
 */
typedef struct thermometer_dht {
    thermometer_t thermometer;
    thermometer_dht_model_t sensor_type;
    gpio_num_t gpio_num;
} thermometer_dht_t;

/**
 * @brief Initialize a DHT sensor and its generic thermometer interface.
 *
 * @param sensor Caller-owned DHT thermometer storage.
 * @param sensor_type DHT sensor model.
 * @param gpio_num GPIO connected to the sensor data pin.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t thermometer_dht_init(thermometer_dht_t *sensor, thermometer_dht_model_t sensor_type,
                               gpio_num_t gpio_num);

/**
 * @brief Deinitialize the generic thermometer interface.
 *
 * @param sensor Initialized DHT thermometer.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t thermometer_dht_deinit(thermometer_dht_t *sensor);

#endif /* THERMOMETER_DHT_H_ */
