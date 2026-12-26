#pragma once

#include <input.h>
#include <i2cdev.h>

typedef struct {
    input_t    input;
    i2c_dev_t *device;
    uint8_t    pin;
} input_pca9557_t;

/** Initialize caller-owned PCA9536 storage after the board initializes i2cdev. */
esp_err_t input_pca9536_init(i2c_dev_t *device, i2c_port_t port, gpio_num_t sda, gpio_num_t scl);
/** Bind a single input to an initialized, shared expander. */
esp_err_t input_pca9557_init(input_pca9557_t *input, i2c_dev_t *device, uint8_t pin);
