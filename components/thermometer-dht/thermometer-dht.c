#include "include/thermometer-dht.h"
#include <dht.h>
#include <math.h>
#include <string.h>

static esp_err_t thermometer_dht_read_measurements(void *context, float *temperature_c,
                                                   float *humidity_percent)
{
    thermometer_dht_t *sensor = context;
    float              humidity;
    float              temperature;
    esp_err_t          rc;

    if (!sensor || (!temperature_c && !humidity_percent))
        return ESP_ERR_INVALID_ARG;

    static const dht_sensor_type_t models[] = {
        [THERMOMETER_DHT11] = DHT_TYPE_DHT11,
        [THERMOMETER_AM2301] = DHT_TYPE_AM2301,
        [THERMOMETER_SI7021] = DHT_TYPE_SI7021,
    };
    rc = dht_read_float_data(models[sensor->sensor_type], sensor->gpio_num, &humidity, &temperature);
    if (rc != ESP_OK)
        return rc;
    if (!isfinite(humidity) || !isfinite(temperature))
        return ESP_ERR_INVALID_RESPONSE;

    if (temperature_c)
        *temperature_c = temperature;
    if (humidity_percent)
        *humidity_percent = humidity;
    return ESP_OK;
}

static const thermometer_backend_t thermometer_dht_backend = {
    .read_measurements = thermometer_dht_read_measurements,
};

esp_err_t thermometer_dht_init(thermometer_dht_t *sensor, thermometer_dht_model_t sensor_type,
                               gpio_num_t gpio_num)
{
    if (!sensor || sensor_type < THERMOMETER_DHT11 || sensor_type > THERMOMETER_SI7021 ||
        gpio_num < 0 || gpio_num >= 64)
        return ESP_ERR_INVALID_ARG;

    memset(sensor, 0, sizeof(*sensor));
    sensor->sensor_type = sensor_type;
    sensor->gpio_num = gpio_num;
    return thermometer_init(&sensor->thermometer, &thermometer_dht_backend, sensor);
}

esp_err_t thermometer_dht_deinit(thermometer_dht_t *sensor)
{
    esp_err_t rc;

    if (!sensor)
        return ESP_ERR_INVALID_ARG;

    rc = thermometer_deinit(&sensor->thermometer);
    if (rc == ESP_OK)
        memset(sensor, 0, sizeof(*sensor));
    return rc;
}
