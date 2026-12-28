#include "include/input.h"

esp_err_t input_init(input_t *input, const input_backend_t *backend, void *context)
{
    if (!input || !backend || !backend->read)
        return ESP_ERR_INVALID_ARG;
    input->backend = backend;
    input->context = context;
    return ESP_OK;
}

esp_err_t input_read(const input_t *input, bool *high)
{
    if (!input || !input->backend || !high)
        return ESP_ERR_INVALID_ARG;
    return input->backend->read(input->context, high);
}

esp_err_t input_deinit(input_t *input)
{
    if (!input || !input->backend)
        return ESP_ERR_INVALID_ARG;
    *input = (input_t){ 0 };
    return ESP_OK;
}
