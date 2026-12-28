#include "include/rgbw.h"

esp_err_t rgbw_init(rgbw_t *light, const rgbw_backend_t *backend, void *context)
{
    if (!light || !backend || !backend->set)
        return ESP_ERR_INVALID_ARG;
    light->backend = backend;
    light->context = context;
    return ESP_OK;
}

esp_err_t rgbw_validate(const rgbw_value_t *value)
{
    if (!value || value->mode < RGBW_DIMMER ||
        value->mode > RGBW_RGB_CCT || value->brightness > 100 || value->color_brightness > 100 ||
        value->temperature > 100)
        return ESP_ERR_INVALID_ARG;
    return ESP_OK;
}

esp_err_t rgbw_set(const rgbw_t *light, const rgbw_value_t *value)
{
    if (!light || !light->backend || rgbw_validate(value) != ESP_OK)
        return ESP_ERR_INVALID_ARG;
    return light->backend->set(light->context, value);
}

esp_err_t rgbw_deinit(rgbw_t *light)
{
    if (!light || !light->backend)
        return ESP_ERR_INVALID_ARG;
    *light = (rgbw_t){ 0 };
    return ESP_OK;
}
