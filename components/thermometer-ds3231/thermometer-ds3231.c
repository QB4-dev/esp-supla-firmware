#include "include/thermometer-ds3231.h"
#include <ds3231.h>
#include <math.h>

esp_err_t rtc_ds3231_init(i2c_dev_t *device, i2c_port_t port, gpio_num_t sda, gpio_num_t scl)
{
    return ds3231_init_desc(device, port, sda, scl);
}

esp_err_t rtc_ds3231_get_time(i2c_dev_t *device, struct tm *time)
{
    return ds3231_get_time(device, time);
}

esp_err_t rtc_ds3231_set_time(i2c_dev_t *device, struct tm *time)
{
    return ds3231_set_time(device, time);
}

static esp_err_t thermometer_ds3231_read_measurements(void *context, float *temperature_c,
                                                      float *humidity_percent)
{
    thermometer_ds3231_t *sensor = context;
    float                 temperature;
    esp_err_t             rc;

    if (!sensor || (!temperature_c && !humidity_percent))
        return ESP_ERR_INVALID_ARG;
    if (humidity_percent)
        return ESP_ERR_NOT_SUPPORTED;
    if (!sensor->i2c_dev)
        return ESP_ERR_INVALID_STATE;

    rc = ds3231_get_temp_float(sensor->i2c_dev, &temperature);
    if (rc != ESP_OK)
        return rc;
    if (!isfinite(temperature))
        return ESP_ERR_INVALID_RESPONSE;

    *temperature_c = temperature + sensor->temp_offset;
    if (!isfinite(*temperature_c))
        return ESP_ERR_INVALID_RESPONSE;
    return ESP_OK;
}

static const thermometer_backend_t thermometer_ds3231_backend = {
    .read_measurements = thermometer_ds3231_read_measurements,
};

esp_err_t thermometer_ds3231_init(thermometer_ds3231_t *sensor)
{
    if (!sensor || !sensor->i2c_dev)
        return ESP_ERR_INVALID_ARG;

    return thermometer_init(&sensor->thermometer, &thermometer_ds3231_backend, sensor);
}

esp_err_t thermometer_ds3231_deinit(thermometer_ds3231_t *sensor)
{
    if (!sensor)
        return ESP_ERR_INVALID_ARG;

    return thermometer_deinit(&sensor->thermometer);
}
