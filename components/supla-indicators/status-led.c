/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/status-led.h"
#include <led.h>
#include <stdlib.h>
#include <stdbool.h>
#include <esp_timer.h>
#include <esp_log.h>

static const char *TAG = "status-led";

struct led_data {
    led_t             led;
    supla_dev_t      *supla_dev;
    bool              manual;
    bool              online_set;
    esp_timer_handle_t state_timer;
};

static esp_err_t led_set_state(struct led_data *led, uint16_t ontime, uint16_t offtime)
{
    return led_set(led->led, ontime, offtime);
}

static void state_timer_callback(void *arg)
{
    struct led_data  *led = arg;
    supla_dev_state_t st;
    esp_err_t         err;

    if (led->manual)
        return;

    if (supla_dev_get_state(led->supla_dev, &st) != SUPLA_RESULT_TRUE)
        return;

    switch (st) {
    case SUPLA_DEV_STATE_CONFIG:
        err = led_set_state(led, 100, 100);
        break;
    case SUPLA_DEV_STATE_IDLE:
        err = led_set_state(led, 1000, 0);
        break;
    case SUPLA_DEV_STATE_INIT:
        err = led_set_state(led, 500, 500);
        break;
    case SUPLA_DEV_STATE_CONNECTED:
        err = led_set_state(led, 200, 200);
        break;
    case SUPLA_DEV_STATE_REGISTERED:
        err = led_set_state(led, 10, 10);
        break;
    case SUPLA_DEV_STATE_ONLINE:
        err = led_set_state(led, led->online_set, 0);
        break;
    default:
        return;
    }

    if (err != ESP_OK)
        ESP_LOGE(TAG, "Failed to update status pattern: %s", esp_err_to_name(err));
}

supla_status_led_t supla_status_led_init(supla_dev_t *dev, const struct status_led_config *config)
{
    struct led_data *led;
    esp_err_t err;

    if (!dev || !config)
        return NULL;
    if (!config->led)
        return NULL;

    led = calloc(1, sizeof(struct led_data));
    if (!led)
        return NULL;

    led->supla_dev = dev;
    led->led = config->led;
    led->online_set = config->online_set;

    const esp_timer_create_args_t state_timer_args = {
        .name = "supla-state",
        .dispatch_method = ESP_TIMER_TASK,
        .callback = state_timer_callback,
        .arg = led,
    };
    err = esp_timer_create(&state_timer_args, &led->state_timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create state timer: %s", esp_err_to_name(err));
        free(led);
        return NULL;
    }
    err = esp_timer_start_periodic(led->state_timer, 1000 * 1000);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start state timer: %s", esp_err_to_name(err));
        esp_timer_delete(led->state_timer);
        free(led);
        return NULL;
    }
    return led;
}

esp_err_t supla_status_led_set(supla_status_led_t led, uint16_t on_ms, uint16_t off_ms)
{
    struct led_data *data = led;
    if (!data)
        return ESP_ERR_INVALID_ARG;

    esp_err_t err = esp_timer_stop(data->state_timer);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
        return err;

    data->manual = true;
    return led_set_state(data, on_ms, off_ms);
}

esp_err_t supla_status_led_enable_state_indication(supla_status_led_t led)
{
    struct led_data *data = led;
    if (!data)
        return ESP_ERR_INVALID_ARG;
    if (!data->manual)
        return ESP_OK;

    data->manual = false;
    esp_err_t err = esp_timer_start_periodic(data->state_timer, 1000 * 1000);
    if (err != ESP_OK) {
        data->manual = true;
        return err;
    }

    state_timer_callback(data);
    return ESP_OK;
}

int supla_status_led_delete(supla_status_led_t led)
{
    struct led_data *data = led;

    if (!data)
        return ESP_ERR_INVALID_ARG;

    esp_err_t err = esp_timer_stop(data->state_timer);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "Failed to stop state timer: %s", esp_err_to_name(err));
        return err;
    }

    err = esp_timer_delete(data->state_timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to delete state timer: %s", esp_err_to_name(err));
        return err;
    }

    free(data);
    return ESP_OK;
}
