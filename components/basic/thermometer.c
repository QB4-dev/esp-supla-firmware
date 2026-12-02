#include "include/thermometer.h"
#include <math.h>
#include <string.h>

static esp_err_t thermometer_read_values(thermometer_t *thermometer,
                                         float *temp,
                                         float *humid)
{
    float     temperature = NAN;
    float     humidity = NAN;
    esp_err_t rc;

    if (!thermometer || !thermometer->initialized || !thermometer->backend ||
        !thermometer->backend->read_measurements ||
        (!temp && !humid))
        return ESP_ERR_INVALID_ARG;

    rc = thermometer->backend->read_measurements(
        thermometer->context, temp ? &temperature : NULL, humid ? &humidity : NULL);
    if (rc != ESP_OK && rc != ESP_ERR_INVALID_RESPONSE)
        return rc;
    if ((temp && !isfinite(temperature)) || (humid && !isfinite(humidity)))
        return ESP_ERR_INVALID_RESPONSE;

    if (temp)
        *temp = temperature;
    if (humid)
        *humid = humidity;
    return rc;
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

esp_err_t thermometer_read(thermometer_t *thermometer, float *temp)
{
    if (!temp)
        return ESP_ERR_INVALID_ARG;
    return thermometer_read_values(thermometer, temp, NULL);
}

esp_err_t thermometer_read_humidity(thermometer_t *thermometer,
                                    float *humid)
{
    if (!humid)
        return ESP_ERR_INVALID_ARG;
    return thermometer_read_values(thermometer, NULL, humid);
}

esp_err_t thermometer_read_measurements(thermometer_t *thermometer,
                                        float *temp, float *humid)
{
    return thermometer_read_values(thermometer, temp, humid);
}

esp_err_t thermometer_deinit(thermometer_t *thermometer)
{
    if (!thermometer || !thermometer->initialized)
        return ESP_ERR_INVALID_ARG;

    memset(thermometer, 0, sizeof(*thermometer));
    return ESP_OK;
}
