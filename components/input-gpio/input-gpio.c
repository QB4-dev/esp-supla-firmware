#include "input-gpio.h"

static esp_err_t read_level(void *context, bool *high)
{
    input_gpio_t *pin = context;
    *high = gpio_get_level(pin->gpio) != 0;
    return ESP_OK;
}

esp_err_t input_gpio_init(input_gpio_t *pin, gpio_num_t gpio, gpio_pull_mode_t pull)
{
    static const input_backend_t backend = { .read = read_level };
    if (!pin || gpio < 0 || !GPIO_IS_VALID_GPIO(gpio) ||
        (pull != GPIO_PULLUP_ONLY && pull != GPIO_PULLDOWN_ONLY && pull != GPIO_FLOATING))
        return ESP_ERR_INVALID_ARG;

    gpio_config_t config = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = pull == GPIO_PULLUP_ONLY,
        .pull_down_en = pull == GPIO_PULLDOWN_ONLY,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&config);
    if (err != ESP_OK)
        return err;
    pin->gpio = gpio;
    return input_init(&pin->input, &backend, pin);
}
