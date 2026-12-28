#include "include/cct.h"

esp_err_t cct_set(const cct_t *cct, uint8_t brightness, uint8_t temperature)
{
    if (!cct || !cct->backend || brightness > 100 || temperature > 100)
        return ESP_ERR_INVALID_ARG;

    const cct_backend_t *backend = cct->backend;
    uint32_t             warm = 100 - temperature;
    uint32_t             cold = temperature;
    uint32_t             divisor = backend->mix == CCT_SPLIT ? 100 : (warm > cold ? warm : cold);
    uint32_t             level = (uint32_t)backend->max_level * brightness;
    return backend->set_levels(cct->context, level * warm / (100 * divisor),
                               level * cold / (100 * divisor));
}

static esp_err_t set_light(void *context, const rgbw_value_t *value)
{
    if (value->mode != RGBW_CCT && value->mode != RGBW_DIMMER)
        return ESP_ERR_NOT_SUPPORTED;
    return cct_set(context, value->brightness, value->mode == RGBW_CCT ? value->temperature : 50);
}

esp_err_t cct_init(cct_t *cct, const cct_backend_t *backend, void *context)
{
    static const rgbw_backend_t light = { .set = set_light };
    if (!cct || !backend || !backend->set_levels || !backend->max_level ||
        (backend->mix != CCT_SPLIT && backend->mix != CCT_NORMALIZED))
        return ESP_ERR_INVALID_ARG;
    cct->backend = backend;
    cct->context = context;
    return rgbw_init(&cct->light, &light, cct);
}

esp_err_t cct_deinit(cct_t *cct)
{
    if (!cct || !cct->backend)
        return ESP_ERR_INVALID_ARG;
    *cct = (cct_t){ 0 };
    return ESP_OK;
}
