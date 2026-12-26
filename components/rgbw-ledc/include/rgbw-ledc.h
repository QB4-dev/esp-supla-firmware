#pragma once

#include <stdbool.h>
#include <driver/gpio.h>
#include <cct.h>

typedef struct {
    rgbw_t   light;
    uint32_t fade_ms;
    bool     warm, cold;
} rgbw_ledc_t;

typedef struct {
    cct_t    cct;
    uint32_t fade_ms;
} cct_ledc_t;

/** Standalone warm/cold PWM pair on LEDC timer 0, channels 0 and 1. */
esp_err_t cct_ledc_init(cct_ledc_t *led, gpio_num_t warm, gpio_num_t cold, uint32_t fade_ms);

/** LEDC timer 0, consecutive channels starting at 0. Use -1 for absent whites. */
esp_err_t rgbw_ledc_init(rgbw_ledc_t *led, gpio_num_t red, gpio_num_t green, gpio_num_t blue,
                         int warm, int cold, uint32_t fade_ms);
esp_err_t rgbw_ledc_dimmer_init(rgbw_ledc_t *led, gpio_num_t gpio, uint32_t fade_ms);
