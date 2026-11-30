/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "thermostat-heat-relay.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <stdlib.h>

#include <esp_log.h>
#include <esp_timer.h>

#define DEFAULT_POLL_INTERVAL_MS 10000

static const char *TAG = "THERMOSTAT_HEAT_RELAY";

struct thermostat_heat_relay {
    relay_t           *relay;
    supla_channel_t  **thermostat_channels;
    size_t             thermostat_count;
    uint32_t           poll_interval_ms;
    esp_timer_handle_t timer;
    SemaphoreHandle_t  mutex;
    bool               enabled;
    bool               relay_state;
};

static bool is_initialized_relay(const relay_t *relay)
{
    return relay && relay->initialized && relay->backend && relay->backend->set_state &&
           relay->backend->get_state;
}

static esp_err_t thermostat_heat_relay_refresh_locked(thermostat_heat_relay_t *heat_relay)
{
    bool any_heating = false;

    for (size_t i = 0; i < heat_relay->thermostat_count; i++) {
        THVACValue value = {};
        int rc = supla_channel_get_value(heat_relay->thermostat_channels[i], &value, sizeof(value));
        if (rc != SUPLA_RESULT_TRUE) {
            ESP_LOGE(TAG, "Failed to read thermostat channel %zu value: %d", i, rc);
            return ESP_FAIL;
        }
        any_heating |= (value.Flags & SUPLA_HVAC_VALUE_FLAG_HEATING) != 0;
    }

    if (any_heating == heat_relay->relay_state)
        return ESP_OK;

    esp_err_t err = relay_set_state(heat_relay->relay, any_heating);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set shared HEAT relay: %s", esp_err_to_name(err));
        return err;
    }

    heat_relay->relay_state = any_heating;
    ESP_LOGI(TAG, "HEAT relay %s", any_heating ? "enabled" : "disabled");
    return ESP_OK;
}

static void thermostat_heat_relay_poll(void *arg)
{
    thermostat_heat_relay_t *heat_relay = arg;

    if (xSemaphoreTake(heat_relay->mutex, portMAX_DELAY) != pdTRUE) {
        ESP_LOGE(TAG, "Failed to lock shared HEAT relay state");
        return;
    }

    if (heat_relay->enabled) {
        esp_err_t err = thermostat_heat_relay_refresh_locked(heat_relay);
        if (err != ESP_OK)
            ESP_LOGE(TAG, "Failed to update shared HEAT relay: %s", esp_err_to_name(err));
    }

    xSemaphoreGive(heat_relay->mutex);
}

thermostat_heat_relay_t *
thermostat_heat_relay_create(const struct thermostat_heat_relay_config *config)
{
    thermostat_heat_relay_t *heat_relay;
    esp_timer_create_args_t  timer_args = {
         .callback = thermostat_heat_relay_poll,
         .name = "heat_relay",
    };

    if (!config || !is_initialized_relay(config->relay) ||
        (config->thermostat_count && !config->thermostat_channels)) {
        ESP_LOGE(TAG, "Invalid aggregate configuration");
        return NULL;
    }

    heat_relay = calloc(1, sizeof(*heat_relay));
    if (!heat_relay) {
        ESP_LOGE(TAG, "Failed to allocate shared HEAT relay state");
        return NULL;
    }

    if (config->thermostat_count) {
        heat_relay->thermostat_channels =
            calloc(config->thermostat_count, sizeof(*heat_relay->thermostat_channels));
        if (!heat_relay->thermostat_channels) {
            ESP_LOGE(TAG, "Failed to allocate thermostat channel list");
            free(heat_relay);
            return NULL;
        }
    }

    for (size_t i = 0; i < config->thermostat_count; i++) {
        supla_channel_config_t channel_config;
        supla_channel_t       *channel = config->thermostat_channels[i];

        if (!channel || supla_channel_get_config(channel, &channel_config) != SUPLA_RESULT_TRUE ||
            channel_config.type != SUPLA_CHANNELTYPE_HVAC) {
            ESP_LOGE(TAG, "Invalid thermostat channel at index %zu", i);
            free(heat_relay->thermostat_channels);
            free(heat_relay);
            return NULL;
        }
        heat_relay->thermostat_channels[i] = channel;
    }

    heat_relay->mutex = xSemaphoreCreateMutex();
    if (!heat_relay->mutex) {
        ESP_LOGE(TAG, "Failed to create shared HEAT relay mutex");
        free(heat_relay->thermostat_channels);
        free(heat_relay);
        return NULL;
    }

    heat_relay->relay = config->relay;
    heat_relay->thermostat_count = config->thermostat_count;
    heat_relay->poll_interval_ms = config->poll_interval_ms ? config->poll_interval_ms :
                                                              DEFAULT_POLL_INTERVAL_MS;
    timer_args.arg = heat_relay;

    esp_err_t err = relay_off(heat_relay->relay);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to turn off physical relay: %s", esp_err_to_name(err));
        vSemaphoreDelete(heat_relay->mutex);
        free(heat_relay->thermostat_channels);
        free(heat_relay);
        return NULL;
    }

    err = esp_timer_create(&timer_args, &heat_relay->timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create polling timer: %s", esp_err_to_name(err));
        vSemaphoreDelete(heat_relay->mutex);
        free(heat_relay->thermostat_channels);
        free(heat_relay);
        return NULL;
    }

    if (heat_relay->thermostat_count) {
        err = thermostat_heat_relay_set_enabled(heat_relay, true);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to start shared HEAT output polling: %s", esp_err_to_name(err));
            esp_err_t cleanup_err = esp_timer_delete(heat_relay->timer);
            if (cleanup_err != ESP_OK)
                ESP_LOGE(TAG, "Failed to delete polling timer during cleanup: %s",
                         esp_err_to_name(cleanup_err));
            cleanup_err = relay_off(heat_relay->relay);
            if (cleanup_err != ESP_OK)
                ESP_LOGE(TAG, "Failed to turn off physical relay during cleanup: %s",
                         esp_err_to_name(cleanup_err));
            vSemaphoreDelete(heat_relay->mutex);
            free(heat_relay->thermostat_channels);
            free(heat_relay);
            return NULL;
        }
    }

    return heat_relay;
}

esp_err_t thermostat_heat_relay_set_enabled(thermostat_heat_relay_t *heat_relay, bool enabled)
{
    esp_err_t err = ESP_OK;
    bool      state_changed;

    if (!heat_relay)
        return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(heat_relay->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    state_changed = heat_relay->enabled != enabled;
    if (heat_relay->enabled == enabled && enabled) {
        xSemaphoreGive(heat_relay->mutex);
        return ESP_OK;
    }

    if (!enabled) {
        heat_relay->enabled = false;
        esp_err_t stop_err = esp_timer_stop(heat_relay->timer);
        if (stop_err == ESP_ERR_INVALID_STATE)
            stop_err = ESP_OK;
        if (stop_err != ESP_OK)
            ESP_LOGE(TAG, "Failed to stop polling timer: %s", esp_err_to_name(stop_err));
        esp_err_t relay_err = relay_off(heat_relay->relay);
        if (relay_err == ESP_OK) {
            if (heat_relay->relay_state)
                ESP_LOGI(TAG, "Shared HEAT relay disabled");
            heat_relay->relay_state = false;
        } else {
            ESP_LOGE(TAG, "Failed to turn off shared HEAT relay: %s", esp_err_to_name(relay_err));
        }
        err = stop_err != ESP_OK ? stop_err : relay_err;
    } else {
        heat_relay->enabled = true;
        err = thermostat_heat_relay_refresh_locked(heat_relay);
        if (err == ESP_OK && heat_relay->thermostat_count)
            err = esp_timer_start_periodic(heat_relay->timer,
                                           (uint64_t)heat_relay->poll_interval_ms * 1000);
        if (err != ESP_OK) {
            heat_relay->enabled = false;
            esp_timer_stop(heat_relay->timer);
            esp_err_t relay_err = relay_off(heat_relay->relay);
            if (relay_err == ESP_OK)
                heat_relay->relay_state = false;
            else
                ESP_LOGE(TAG, "Failed to turn off shared HEAT relay: %s",
                         esp_err_to_name(relay_err));
        }
    }

    if (err == ESP_OK && state_changed)
        ESP_LOGI(TAG, "Shared HEAT relay polling %s", enabled ? "enabled" : "disabled");

    xSemaphoreGive(heat_relay->mutex);
    return err;
}

esp_err_t thermostat_heat_relay_delete(thermostat_heat_relay_t *heat_relay)
{
    if (!heat_relay)
        return ESP_ERR_INVALID_ARG;

    esp_err_t err = thermostat_heat_relay_set_enabled(heat_relay, false);
    if (err != ESP_OK)
        return err;

    err = esp_timer_delete(heat_relay->timer);
    if (err != ESP_OK)
        return err;

    vSemaphoreDelete(heat_relay->mutex);
    free(heat_relay->thermostat_channels);
    free(heat_relay);
    return ESP_OK;
}
