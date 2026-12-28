#pragma once

#include <input.h>
#include <driver/gpio.h>

typedef struct {
    input_t    input;
    gpio_num_t gpio;
} input_gpio_t;

esp_err_t input_gpio_init(input_gpio_t *pin, gpio_num_t gpio, gpio_pull_mode_t pull);
