#include "include/thermometer.h"
#include <math.h>
#include <string.h>

static esp_err_t thermometer_read_values(thermometer_t *thermometer,
                                         float *temperature_c,
                                         float *humidity_percent)
{
    float     temperature = NAN;
    float     humidity = NAN;
    esp_err_t rc;

    if (!thermometer || !thermometer->initialized || !thermometer->backend ||
        !thermometer->backend->read_measurements ||
        (!temperature_c && !humidity_percent))
        return ESP_ERR_INVALID_ARG;

    rc = thermometer->backend->read_measurements(
        thermometer->context, temperature_c ? &temperature : NULL,
        humidity_percent ? &humidity : NULL);
    if (rc != ESP_OK)
        return rc;
    if ((temperature_c && !isfinite(temperature)) ||
        (humidity_percent && !isfinite(humidity)))
        return ESP_ERR_INVALID_RESPONSE;

    if (temperature_c)
        *temperature_c = temperature;
    if (humidity_percent)
        *humidity_percent = humidity;
    return ESP_OK;
}

esp_err_t thermometer_init(thermometer_t *thermometer,
                           const thermometer_backend_t *backend, void *context)
{
    if (!thermometer || !backend || !backend->read_measurements)
        return ESP_ERR_INVALID_ARG;

    thermometer->backend = backend;
    thermometer->context = context;
    thermometer->initialized = true;
    return ESP_OK;
}

esp_err_t thermometer_read(thermometer_t *thermometer, float *temperature_c)
{
    if (!temperature_c)
        return ESP_ERR_INVALID_ARG;
    return thermometer_read_values(thermometer, temperature_c, NULL);
}

esp_err_t thermometer_read_humidity(thermometer_t *thermometer,
                                    float *humidity_percent)
{
    if (!humidity_percent)
        return ESP_ERR_INVALID_ARG;
    return thermometer_read_values(thermometer, NULL, humidity_percent);
}

esp_err_t thermometer_read_measurements(thermometer_t *thermometer,
                                        float *temperature_c,
                                        float *humidity_percent)
{
    return thermometer_read_values(thermometer, temperature_c, humidity_percent);
}

esp_err_t thermometer_deinit(thermometer_t *thermometer)
{
    if (!thermometer || !thermometer->initialized)
        return ESP_ERR_INVALID_ARG;

    memset(thermometer, 0, sizeof(*thermometer));
    return ESP_OK;
}
