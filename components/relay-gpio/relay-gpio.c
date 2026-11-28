#include "include/relay-gpio.h"

static esp_err_t relay_gpio_set_state(void *context, bool is_on)
{
    const relay_gpio_config_t *config = context;
    int                        level = is_on == config->active_high;

    return gpio_set_level(config->gpio_num, level);
}

static esp_err_t relay_gpio_get_state(void *context, bool *is_on)
{
    const relay_gpio_config_t *config = context;
    int                        level;

    if (!is_on)
        return ESP_ERR_INVALID_ARG;

    level = gpio_get_level(config->gpio_num);
    if (level < 0)
        return ESP_FAIL;

    *is_on = (level != 0) == config->active_high;
    return ESP_OK;
}

static const relay_backend_t relay_gpio_backend = {
    .set_state = relay_gpio_set_state,
    .get_state = relay_gpio_get_state,
};

#ifdef CONFIG_IDF_TARGET_ESP8266
#define RELAY_GPIO_MODE GPIO_MODE_OUTPUT
#else
#define RELAY_GPIO_MODE GPIO_MODE_INPUT_OUTPUT
#endif

esp_err_t relay_gpio_init(relay_t *relay, relay_gpio_config_t *config)
{
    gpio_config_t io_conf;
    esp_err_t     rc;

    if (!relay || !config || config->gpio_num < 0 || config->gpio_num >= 64)
        return ESP_ERR_INVALID_ARG;

    io_conf = (gpio_config_t){
        .pin_bit_mask = 1ULL << config->gpio_num,
        .mode = RELAY_GPIO_MODE,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    rc = gpio_config(&io_conf);
    if (rc != ESP_OK)
        return rc;

    return relay_init(relay, &relay_gpio_backend, config);
}
