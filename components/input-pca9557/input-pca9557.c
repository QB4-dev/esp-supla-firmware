#include "input-pca9557.h"
#include <pca9557.h>

static esp_err_t read_level(void *context, bool *high)
{
    input_pca9557_t *input = context;
    uint32_t         level;
    esp_err_t        err = pca9557_get_level(input->device, input->pin, &level);
    if (err == ESP_OK)
        *high = level != 0;
    return err;
}

esp_err_t input_pca9536_init(i2c_dev_t *device, i2c_port_t port, gpio_num_t sda, gpio_num_t scl)
{
    return pca9557_init_desc(device, PCA9536_I2C_ADDR, port, sda, scl);
}

esp_err_t input_pca9557_init(input_pca9557_t *input, i2c_dev_t *device, uint8_t pin)
{
    static const input_backend_t backend = { .read = read_level };
    if (!input || !device || pin >= (device->addr == PCA9536_I2C_ADDR ? 4 : 8))
        return ESP_ERR_INVALID_ARG;
    esp_err_t err = pca9557_set_mode(device, pin, PCA9557_MODE_INPUT);
    if (err != ESP_OK)
        return err;
    input->device = device;
    input->pin = pin;
    return input_init(&input->input, &backend, input);
}
