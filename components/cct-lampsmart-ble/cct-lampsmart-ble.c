/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "cct-lampsmart-ble.h"
#include <lampsmart_ble.h>
#include <freertos/task.h>

#define POWER_ON_DELAY_MS 3000

static const lampsmart_variant_t protocols[] = {
    [CCT_LAMPSMART_V3] = LAMPSMART_VARIANT_3,
    [CCT_LAMPSMART_V2] = LAMPSMART_VARIANT_2,
    [CCT_LAMPSMART_V1A] = LAMPSMART_VARIANT_1A,
    [CCT_LAMPSMART_V1B] = LAMPSMART_VARIANT_1B,
};

static esp_err_t power_on(cct_lampsmart_t *lamp)
{
    if (!lamp->power || lamp->power->state)
        return ESP_OK;
    esp_err_t err = relay_on(lamp->power);
    if (err == ESP_OK)
        vTaskDelay(pdMS_TO_TICKS(POWER_ON_DELAY_MS));
    return err;
}

static esp_err_t set_levels(void *context, uint16_t warm, uint16_t cold)
{
    cct_lampsmart_t *lamp = context;
    if (!xSemaphoreTake(lamp->mutex, pdMS_TO_TICKS(5000)))
        return ESP_ERR_TIMEOUT;
    esp_err_t err = ESP_OK;
    if (!warm && !cold) {
        if (lamp->power && lamp->power->state)
            err = relay_off(lamp->power);
        if (err == ESP_OK)
            err = lampsmart_ble_turn_off(lamp->controller);
    } else {
        err = power_on(lamp);
        if (err == ESP_OK)
            err = lampsmart_ble_set_levels(lamp->controller, cold, warm);
    }
    xSemaphoreGive(lamp->mutex);
    return err;
}

esp_err_t cct_lampsmart_init(cct_lampsmart_t *lamp, cct_lampsmart_variant_t variant,
                             uint32_t group_id, relay_t *power)
{
    static const cct_backend_t backend = {
        .set_levels = set_levels,
        .max_level = 255,
        .mix = CCT_NORMALIZED,
    };
    if (!lamp || (unsigned)variant > CCT_LAMPSMART_V1B ||
        (power && (!power->initialized || power->state)))
        return ESP_ERR_INVALID_ARG;
    lampsmart_ble_config_t config = LAMPSMART_BLE_CONFIG_DEFAULT();
    config.variant = protocols[variant];
    config.group_id = group_id;
    *lamp = (cct_lampsmart_t){ .power = power, .mutex = xSemaphoreCreateMutex() };
    if (!lamp->mutex)
        return ESP_ERR_NO_MEM;
    esp_err_t err = lampsmart_ble_init(&lamp->controller, &config);
    if (err == ESP_OK)
        err = cct_init(&lamp->cct, &backend, lamp);
    if (err != ESP_OK) {
        lampsmart_ble_deinit(lamp->controller);
        vSemaphoreDelete(lamp->mutex);
        *lamp = (cct_lampsmart_t){ 0 };
    }
    return err;
}

esp_err_t cct_lampsmart_configure(cct_lampsmart_t *lamp, cct_lampsmart_variant_t variant,
                                  uint32_t group_id)
{
    if (!lamp || !lamp->controller || (unsigned)variant > CCT_LAMPSMART_V1B)
        return ESP_ERR_INVALID_ARG;
    if (!xSemaphoreTake(lamp->mutex, pdMS_TO_TICKS(5000)))
        return ESP_ERR_TIMEOUT;
    lampsmart_ble_config_t config;
    esp_err_t              err = lampsmart_ble_get_config(lamp->controller, &config);
    if (err == ESP_OK) {
        config.variant = protocols[variant];
        config.group_id = group_id;
        err = lampsmart_ble_set_config(lamp->controller, &config);
    }
    xSemaphoreGive(lamp->mutex);
    return err;
}

esp_err_t cct_lampsmart_pair(cct_lampsmart_t *lamp)
{
    if (!lamp || !lamp->controller)
        return ESP_ERR_INVALID_ARG;
    if (!xSemaphoreTake(lamp->mutex, pdMS_TO_TICKS(5000)))
        return ESP_ERR_TIMEOUT;
    esp_err_t err = ESP_OK;
    if (lamp->power) {
        err = relay_off(lamp->power);
        if (err == ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            err = power_on(lamp);
        }
    }
    if (err == ESP_OK)
        err = lampsmart_ble_pair(lamp->controller);
    xSemaphoreGive(lamp->mutex);
    return err;
}

esp_err_t cct_lampsmart_deinit(cct_lampsmart_t *lamp)
{
    if (!lamp || !lamp->controller)
        return ESP_ERR_INVALID_ARG;
    if (lamp->power && lamp->power->state) {
        esp_err_t err = relay_off(lamp->power);
        if (err != ESP_OK)
            return err;
    }
    lampsmart_ble_deinit(lamp->controller);
    vSemaphoreDelete(lamp->mutex);
    *lamp = (cct_lampsmart_t){ 0 };
    return ESP_OK;
}
