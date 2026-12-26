#pragma once

#include <stdbool.h>
#include <driver/gpio.h>
#include <rgbw.h>

typedef struct {
    rgbw_t   light;
    uint32_t fade_ms;
    bool     warm, cold;
} rgbw_ledc_t;

/** LEDC timer 0, consecutive channels starting at 0. Use -1 for absent whites. */
esp_err_t rgbw_ledc_init(rgbw_ledc_t *led, gpio_num_t red, gpio_num_t green, gpio_num_t blue,
                         int warm, int cold, uint32_t fade_ms);
esp_err_t rgbw_ledc_dimmer_init(rgbw_ledc_t *led, gpio_num_t gpio, uint32_t fade_ms);
