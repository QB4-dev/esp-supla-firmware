#include "rgbw-ledc.h"
#include <driver/ledc.h>

#define MAX_DUTY ((1U << LEDC_TIMER_13_BIT) - 1)

static esp_err_t fade(ledc_channel_t channel, uint32_t duty, uint32_t ms)
{
    esp_err_t err = ledc_set_fade_with_time(LEDC_LOW_SPEED_MODE, channel, duty, ms);
    if (err != ESP_OK)
        return err;
    return ledc_fade_start(LEDC_LOW_SPEED_MODE, channel, LEDC_FADE_NO_WAIT);
}

static esp_err_t set_dimmer(void *context, const rgbw_value_t *value)
{
    rgbw_ledc_t *led = context;
    if (value->mode != RGBW_DIMMER)
        return ESP_ERR_NOT_SUPPORTED;
    return fade(LEDC_CHANNEL_0, value->brightness * MAX_DUTY / 100, led->fade_ms);
}

static esp_err_t set_fixture(void *context, const rgbw_value_t *value)
{
    rgbw_ledc_t *led = context;
    uint32_t     white = value->brightness * MAX_DUTY / 100;
    uint32_t     color = value->color_brightness * MAX_DUTY;
    bool         cct = value->mode == RGBW_CCT || value->mode == RGBW_RGB_CCT;
    if (cct && (!led->warm || !led->cold))
        return ESP_ERR_NOT_SUPPORTED;
    if (value->mode == RGBW_RGB)
        white = 0;
    if (value->mode == RGBW_CCT)
        color = 0;

    uint32_t duties[] = {
        value->red * color / 25500,
        value->green * color / 25500,
        value->blue * color / 25500,
        cct ? white * (100 - value->temperature) / 100 : white,
        cct ? white * value->temperature / 100 : white,
    };
    for (int i = 0; i < 3 + led->warm + led->cold; i++) {
        esp_err_t err = fade(i, value->mode == RGBW_DIMMER ? white : duties[i], led->fade_ms);
        if (err != ESP_OK)
            return err;
    }
    return ESP_OK;
}

static esp_err_t setup(rgbw_ledc_t *led, const int *pins, int count, uint32_t fade_ms,
                       const rgbw_backend_t *backend)
{
    ledc_timer_config_t timer = {
        .timer_num = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_13_BIT,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .freq_hz = 200,
    };
    esp_err_t err = ledc_timer_config(&timer);
    if (err != ESP_OK)
        return err;
    for (int i = 0; i < count; i++) {
        ledc_channel_config_t channel = {
            .channel = i,
            .gpio_num = pins[i],
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .timer_sel = LEDC_TIMER_0,
        };
        err = ledc_channel_config(&channel);
        if (err != ESP_OK)
            return err;
    }
    err = ledc_fade_func_install(0);
    if (err != ESP_OK)
        return err;
    led->fade_ms = fade_ms < 10 ? 10 : fade_ms;
    return rgbw_init(&led->light, backend, led);
}

esp_err_t rgbw_ledc_init(rgbw_ledc_t *led, gpio_num_t red, gpio_num_t green, gpio_num_t blue,
                         int warm, int cold, uint32_t fade_ms)
{
    static const rgbw_backend_t backend = { .set = set_fixture };
    if (!led)
        return ESP_ERR_INVALID_ARG;
    led->warm = warm >= 0;
    led->cold = cold >= 0;
    int pins[] = { red, green, blue, led->warm ? warm : cold, cold };
    return setup(led, pins, 3 + led->warm + led->cold, fade_ms, &backend);
}

esp_err_t rgbw_ledc_dimmer_init(rgbw_ledc_t *led, gpio_num_t gpio, uint32_t fade_ms)
{
    static const rgbw_backend_t backend = { .set = set_dimmer };
    if (!led)
        return ESP_ERR_INVALID_ARG;
    int pin = gpio;
    return setup(led, &pin, 1, fade_ms, &backend);
}
