/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/thermometer-channel.h"
#include <stdlib.h>
#include <math.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#define DEFAULT_POLL_INTERVAL_MS 10000
#define POLL_TASK_STACK_SIZE 8192

static const char *TAG = "thermometer-channel";

struct thermometer_channel_data {
    thermometer_t    *thermometer;
    TickType_t        poll_interval;
    TaskHandle_t      poll_task;
    SemaphoreHandle_t sample_mutex;
    SemaphoreHandle_t task_stopped;
    bool              include_humidity;
    bool              has_sample;
    esp_err_t         read_error;
    float             temperature_c;
    float             humidity_percent;
};

static void thermometer_poll_task(void *arg)
{
    supla_channel_t                 *channel = arg;
    struct thermometer_channel_data *data = supla_channel_get_data(channel);
    int                              ch_id = supla_channel_get_assigned_number(channel);

    if (!data) {
        ESP_LOGE(TAG, "ch[%d]: thermometer channel data is unavailable", ch_id);
        vTaskDelete(NULL);
        return;
    }

    for (;;) {
        if (ch_id < 0)
            ch_id = supla_channel_get_assigned_number(channel);

        float     temperature_c = NAN;
        float     humidity_percent = NAN;
        esp_err_t err = thermometer_read_measurements(
            data->thermometer, &temperature_c,
            data->include_humidity ? &humidity_percent : NULL);
        bool sample_available =
            err == ESP_OK ||
            (err == ESP_ERR_INVALID_RESPONSE && isfinite(temperature_c) &&
             (!data->include_humidity || isfinite(humidity_percent)));

        if (!sample_available) {
            ESP_LOGW(TAG, "ch[%d]: failed to read thermometer: %s", ch_id, esp_err_to_name(err));
            if (xSemaphoreTake(data->sample_mutex, portMAX_DELAY) != pdTRUE) {
                ESP_LOGE(TAG, "ch[%d]: failed to lock thermometer sample after read error", ch_id);
            } else {
                data->has_sample = false;
                data->read_error =
                    err == ESP_OK ? ESP_ERR_INVALID_RESPONSE : err;
                if (xSemaphoreGive(data->sample_mutex) != pdTRUE)
                    ESP_LOGE(TAG, "ch[%d]: failed to unlock thermometer sample", ch_id);
            }
        } else if (xSemaphoreTake(data->sample_mutex, portMAX_DELAY) != pdTRUE) {
            ESP_LOGE(TAG, "ch[%d]: failed to lock thermometer sample", ch_id);
        } else {
            data->temperature_c = temperature_c;
            if (data->include_humidity)
                data->humidity_percent = humidity_percent;
            data->has_sample = true;
            data->read_error = err;
            if (xSemaphoreGive(data->sample_mutex) != pdTRUE) {
                ESP_LOGE(TAG, "ch[%d]: failed to unlock thermometer sample", ch_id);
            } else {
                int result = data->include_humidity ?
                                 supla_channel_set_humidtemp_value(channel, humidity_percent,
                                                                   temperature_c) :
                                 supla_channel_set_double_value(channel, temperature_c);
                if (result != SUPLA_RESULT_TRUE)
                    ESP_LOGE(TAG, "ch[%d]: failed to publish thermometer value: %d", ch_id, result);
            }
        }

        if (ulTaskNotifyTake(pdTRUE, data->poll_interval) != 0)
            break;
    }

    if (xSemaphoreGive(data->task_stopped) != pdTRUE)
        ESP_LOGE(TAG, "ch[%d]: failed to signal thermometer polling task exit", ch_id);
    vTaskSuspend(NULL);
}

supla_channel_t *supla_thermometer_channel_create(const struct thermometer_channel_config *config)
{
    if (!config || !config->thermometer || !config->thermometer->initialized ||
        !config->thermometer->backend || !config->thermometer->backend->read_measurements)
        return NULL;

    const supla_channel_config_t channel_config = {
        .type = config->include_humidity ? SUPLA_CHANNELTYPE_HUMIDITYANDTEMPSENSOR :
                                           SUPLA_CHANNELTYPE_THERMOMETER,
        .supported_functions = config->include_humidity ? SUPLA_CHANNELFNC_HUMIDITYANDTEMPERATURE :
                                                          SUPLA_CHANNELFNC_THERMOMETER,
        .default_function = config->include_humidity ? SUPLA_CHANNELFNC_HUMIDITYANDTEMPERATURE :
                                                       SUPLA_CHANNELFNC_THERMOMETER,
        .default_caption = config->default_caption,
        .flags = SUPLA_CHANNEL_FLAG_CHANNELSTATE,
        .sync_values_onchange = 1,
    };

    supla_channel_t *channel = supla_channel_create(&channel_config);
    if (!channel)
        return NULL;

    struct thermometer_channel_data *data = calloc(1, sizeof(*data));
    if (!data) {
        supla_channel_free(channel);
        return NULL;
    }

    data->thermometer = config->thermometer;
    data->include_humidity = config->include_humidity;
    data->read_error = ESP_ERR_INVALID_STATE;
    uint32_t interval_ms = config->poll_interval_ms ? config->poll_interval_ms :
                                                      DEFAULT_POLL_INTERVAL_MS;
    data->poll_interval = pdMS_TO_TICKS(interval_ms);
    if (data->poll_interval == 0)
        data->poll_interval = 1;

    data->sample_mutex = xSemaphoreCreateMutex();
    data->task_stopped = xSemaphoreCreateBinary();
    if (!data->sample_mutex || !data->task_stopped) {
        ESP_LOGE(TAG, "Failed to create thermometer channel synchronization");
        goto fail;
    }

    supla_channel_set_data(channel, data);
    if (xTaskCreate(thermometer_poll_task, "thermometer", POLL_TASK_STACK_SIZE, channel,
                    tskIDLE_PRIORITY + 1, &data->poll_task) != pdPASS) {
        ESP_LOGE(TAG, "Failed to create thermometer polling task");
        supla_channel_set_data(channel, NULL);
        goto fail;
    }
    return channel;

fail:
    if (data->task_stopped)
        vSemaphoreDelete(data->task_stopped);
    if (data->sample_mutex)
        vSemaphoreDelete(data->sample_mutex);
    free(data);
    supla_channel_free(channel);
    return NULL;
}

esp_err_t supla_thermometer_channel_get_local(supla_channel_t *channel, float *temperature_c,
                                              float *humidity_percent)
{
    if (!channel || (!temperature_c && !humidity_percent))
        return ESP_ERR_INVALID_ARG;

    struct thermometer_channel_data *data = supla_channel_get_data(channel);
    if (!data)
        return ESP_ERR_INVALID_STATE;
    if (humidity_percent && !data->include_humidity)
        return ESP_ERR_NOT_SUPPORTED;
    if (xSemaphoreTake(data->sample_mutex, portMAX_DELAY) != pdTRUE)
        return ESP_FAIL;

    esp_err_t err = ESP_OK;
    if (!data->has_sample) {
        err = data->read_error != ESP_OK ? data->read_error : ESP_ERR_INVALID_STATE;
    } else {
        if (temperature_c)
            *temperature_c = data->temperature_c;
        if (humidity_percent)
            *humidity_percent = data->humidity_percent;
        err = data->read_error;
    }

    if (xSemaphoreGive(data->sample_mutex) != pdTRUE && err == ESP_OK)
        err = ESP_FAIL;
    return err;
}

int supla_thermometer_channel_delete(supla_channel_t *channel)
{
    if (!channel)
        return ESP_ERR_INVALID_ARG;

    struct thermometer_channel_data *data = supla_channel_get_data(channel);
    if (!data)
        return ESP_ERR_INVALID_ARG;

    xTaskNotifyGive(data->poll_task);
    if (xSemaphoreTake(data->task_stopped, portMAX_DELAY) != pdTRUE)
        return ESP_FAIL;
    vTaskDelete(data->poll_task);

    supla_channel_set_data(channel, NULL);
    vSemaphoreDelete(data->task_stopped);
    vSemaphoreDelete(data->sample_mutex);
    free(data);
    return supla_channel_free(channel);
}
