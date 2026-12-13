#include "include/led.h"
#include <stdlib.h>
#include <esp_log.h>
#include <esp_timer.h>

static const char *TAG = "led";

struct led {
    struct led_config config;
    bool on;
    uint16_t ontime;
    uint16_t offtime;
    esp_timer_handle_t timer;
};

static esp_err_t led_write(led_t led)
{
    return gpio_set_level(led->config.gpio, led->on != led->config.inv_logic);
}

static void led_timer_callback(void *arg)
{
    led_t led = arg;

    led->on = !led->on;
    esp_err_t err = led_write(led);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to update LED: %s", esp_err_to_name(err));
        return;
    }

    err = esp_timer_start_once(led->timer,
                               (uint64_t)(led->on ? led->ontime : led->offtime) * 1000);
    if (err != ESP_OK)
        ESP_LOGE(TAG, "Failed to restart LED timer: %s", esp_err_to_name(err));
}

esp_err_t led_init(led_t *led, const struct led_config *config)
{
    gpio_config_t gpio_conf;
    esp_err_t err;

    if (!led || !config || config->gpio < 0 || config->gpio >= 64)
        return ESP_ERR_INVALID_ARG;

    *led = NULL;
    led_t data = calloc(1, sizeof(*data));
    if (!data)
        return ESP_ERR_NO_MEM;

    data->config = *config;
    gpio_conf = (gpio_config_t){
        .pin_bit_mask = 1ULL << config->gpio,
        .mode = GPIO_MODE_OUTPUT,
        .intr_type = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&gpio_conf);
    if (err != ESP_OK) {
        free(data);
        return err;
    }

    err = led_write(data);
    if (err != ESP_OK) {
        free(data);
        return err;
    }

    const esp_timer_create_args_t timer_args = {
        .name = "led",
        .dispatch_method = ESP_TIMER_TASK,
        .callback = led_timer_callback,
        .arg = data,
    };
    err = esp_timer_create(&timer_args, &data->timer);
    if (err != ESP_OK) {
        free(data);
        return err;
    }

    *led = data;
    return ESP_OK;
}

esp_err_t led_set(led_t led, uint16_t on_ms, uint16_t off_ms)
{
    if (!led)
        return ESP_ERR_INVALID_ARG;

    esp_err_t err = esp_timer_stop(led->timer);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
        return err;

    led->ontime = on_ms;
    led->offtime = off_ms;
    led->on = on_ms != 0;

    err = led_write(led);
    if (err != ESP_OK || on_ms == 0 || off_ms == 0)
        return err;

    return esp_timer_start_once(led->timer, (uint64_t)on_ms * 1000);
}

esp_err_t led_delete(led_t led)
{
    if (!led)
        return ESP_ERR_INVALID_ARG;

    esp_err_t err = esp_timer_stop(led->timer);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
        return err;

    err = esp_timer_delete(led->timer);
    if (err != ESP_OK)
        return err;

    free(led);
    return ESP_OK;
}
