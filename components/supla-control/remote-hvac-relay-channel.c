/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/remote-hvac-relay-channel.h"

#include <hvac-source-protocol.h>
#include <hvac-source-rx.h>

#include <stdlib.h>
#include <string.h>

#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

static const char *TAG = "REMOTE_HVAC_RELAY";

struct remote_hvac_relay_state {
    relay_t          *relay;
    hvac_source_rx_t  receiver;
    supla_channel_t  *channel;
    remote_hvac_relay_state_changed_cb_t on_state_changed;
    void              *callback_context;
    SemaphoreHandle_t mutex;
    SemaphoreHandle_t relay_mutex;
    bool              enabled;
    bool              relay_state;
    bool              relay_value_valid;
    bool              reported_relay_state;
};

static esp_err_t remote_hvac_relay_publish_locked(struct remote_hvac_relay_state *state, bool force)
{
    if (!force && state->relay_value_valid && state->reported_relay_state == state->relay_state)
        return ESP_OK;

    if (supla_channel_get_assigned_number(state->channel) < 0) {
        state->relay_value_valid = false;
        return ESP_OK;
    }

    TRelayChannel_Value value = { .hi = state->relay_state ? 1 : 0 };
    if (supla_channel_set_relay_value(state->channel, &value) != SUPLA_RESULT_TRUE) {
        ESP_LOGE(TAG, "ch[%d]: failed to publish relay value",
                 supla_channel_get_assigned_number(state->channel));
        return ESP_FAIL;
    }

    state->reported_relay_state = state->relay_state;
    state->relay_value_valid = true;
    return ESP_OK;
}

static esp_err_t remote_hvac_relay_set_locked(struct remote_hvac_relay_state *state, bool enabled,
                                              bool force_publish)
{
    bool changed = enabled != state->relay_state;
    if (changed) {
        if (xSemaphoreTake(state->relay_mutex, portMAX_DELAY) != pdTRUE)
            return ESP_ERR_TIMEOUT;
        esp_err_t err = relay_set_state(state->relay, enabled);
        if (xSemaphoreGive(state->relay_mutex) != pdTRUE && err == ESP_OK)
            err = ESP_FAIL;
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "ch[%d]: relay update failed: %s",
                     supla_channel_get_assigned_number(state->channel), esp_err_to_name(err));
            return err;
        }
        state->relay_state = enabled;
        if (state->on_state_changed)
            state->on_state_changed(state->callback_context, enabled);
        ESP_LOGI(TAG, "ch[%d]: relay %s", supla_channel_get_assigned_number(state->channel),
                 enabled ? "ON" : "OFF");
    }

    if (force_publish || !state->relay_value_valid || changed ||
        state->reported_relay_state != state->relay_state)
        return remote_hvac_relay_publish_locked(state, true);
    return ESP_OK;
}

static void remote_hvac_relay_state_changed(void *context, bool enabled)
{
    struct remote_hvac_relay_state *state = context;
    if (!state || xSemaphoreTake(state->mutex, portMAX_DELAY) != pdTRUE) {
        ESP_LOGE(TAG, "Failed to lock receiver channel state");
        return;
    }

    esp_err_t err = remote_hvac_relay_set_locked(state, state->enabled && enabled, false);
    xSemaphoreGive(state->mutex);
    if (err != ESP_OK)
        ESP_LOGE(TAG, "Failed to update receiver channel state: %s", esp_err_to_name(err));
}

static bool remote_hvac_relay_cleanup(struct remote_hvac_relay_state *state)
{
    if (state->receiver.private_state) {
        esp_err_t err = hvac_source_rx_deinit(&state->receiver);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to stop HVAC source receiver: %s", esp_err_to_name(err));
            return false;
        }
    }
    if (state->mutex)
        vSemaphoreDelete(state->mutex);
    if (state->relay_mutex)
        vSemaphoreDelete(state->relay_mutex);
    free(state);
    return true;
}

supla_channel_t *
remote_hvac_relay_channel_create(supla_dev_t                                   *device,
                                 const struct remote_hvac_relay_channel_config *config)
{
    if (!device || !config || !config->relay || !config->relay->initialized ||
        !config->relay->backend || !config->relay->backend->set_state ||
        !config->relay->backend->get_state || !config->shared_secret || config->group_id == 0 ||
        config->fail_off_timeout_seconds == 0 ||
        config->fail_off_timeout_seconds > UINT32_MAX / 1000)
        return NULL;

    size_t key_len = strnlen(config->shared_secret, HVAC_SOURCE_PROTOCOL_KEY_MAX_LEN + 1);
    if (key_len < HVAC_SOURCE_PROTOCOL_KEY_MIN_LEN || key_len > HVAC_SOURCE_PROTOCOL_KEY_MAX_LEN)
        return NULL;

    struct remote_hvac_relay_state *state = calloc(1, sizeof(*state));
    if (!state)
        return NULL;
    state->mutex = xSemaphoreCreateMutex();
    state->relay_mutex = xSemaphoreCreateMutex();
    if (!state->mutex || !state->relay_mutex) {
        if (state->mutex)
            vSemaphoreDelete(state->mutex);
        if (state->relay_mutex)
            vSemaphoreDelete(state->relay_mutex);
        free(state);
        return NULL;
    }

    state->relay = config->relay;
    state->on_state_changed = config->on_state_changed;
    state->callback_context = config->callback_context;
    esp_err_t err;
    if (xSemaphoreTake(state->relay_mutex, portMAX_DELAY) != pdTRUE)
        err = ESP_ERR_TIMEOUT;
    else {
        err = relay_set_state(state->relay, false);
        if (xSemaphoreGive(state->relay_mutex) != pdTRUE && err == ESP_OK)
            err = ESP_FAIL;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize relay output: %s", esp_err_to_name(err));
        remote_hvac_relay_cleanup(state);
        return NULL;
    }

    const supla_channel_config_t channel_config = {
        .type = SUPLA_CHANNELTYPE_RELAY,
        .supported_functions = SUPLA_BIT_FUNC_HEATORCOLDSOURCESWITCH,
        .default_function = SUPLA_CHANNELFNC_HEATORCOLDSOURCESWITCH,
        .default_caption = "Remote HVAC Relay",
        .flags = SUPLA_CHANNEL_FLAG_CHANNELSTATE,
    };
    supla_channel_t *channel = supla_channel_create(&channel_config);
    if (!channel) {
        remote_hvac_relay_cleanup(state);
        return NULL;
    }
    state->channel = channel;
    state->enabled = true;
    supla_channel_set_data(channel, state);

    hvac_source_rx_config_t rx_config = {
        .group_id = config->group_id,
        .key = (const uint8_t *)config->shared_secret,
        .key_len = key_len,
        .port = config->port,
        .no_frame_timeout_ms = config->fail_off_timeout_seconds * 1000,
        .output = state->relay,
        .output_mutex = state->relay_mutex,
        .on_state_changed = remote_hvac_relay_state_changed,
        .callback_context = state,
    };
    err = hvac_source_rx_init(&state->receiver, &rx_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize HVAC source receiver: %s", esp_err_to_name(err));
        supla_channel_set_data(channel, NULL);
        supla_channel_free(channel);
        remote_hvac_relay_cleanup(state);
        return NULL;
    }

    if (supla_dev_add_channel(device, channel) != SUPLA_RESULT_TRUE) {
        if (remote_hvac_relay_cleanup(state)) {
            supla_channel_set_data(channel, NULL);
            supla_channel_free(channel);
        }
        return NULL;
    }

    if (xSemaphoreTake(state->mutex, portMAX_DELAY) == pdTRUE) {
        err = remote_hvac_relay_set_locked(state, state->relay_state, true);
        xSemaphoreGive(state->mutex);
    } else {
        err = ESP_ERR_TIMEOUT;
    }
    if (err != ESP_OK)
        ESP_LOGE(TAG, "Failed to publish initial relay state: %s", esp_err_to_name(err));
    return channel;
}

esp_err_t remote_hvac_relay_channel_set_enabled(supla_channel_t *channel, bool enabled)
{
    struct remote_hvac_relay_state *state = channel ? supla_channel_get_data(channel) : NULL;
    if (!state)
        return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(state->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;

    state->enabled = enabled;
    esp_err_t err = ESP_OK;
    if (!enabled)
        err = remote_hvac_relay_set_locked(state, false, true);
    xSemaphoreGive(state->mutex);

    if (state->receiver.private_state) {
        esp_err_t receiver_err = hvac_source_rx_set_enabled(&state->receiver, enabled);
        if (err == ESP_OK)
            err = receiver_err;
    }
    return err;
}

esp_err_t remote_hvac_relay_channel_delete(supla_channel_t *channel)
{
    if (!channel)
        return ESP_ERR_INVALID_ARG;
    struct remote_hvac_relay_state *state = supla_channel_get_data(channel);
    if (!state)
        return ESP_ERR_INVALID_STATE;

    esp_err_t err = remote_hvac_relay_channel_set_enabled(channel, false);
    if (err != ESP_OK)
        return err;

    if (state->receiver.private_state) {
        err = hvac_source_rx_deinit(&state->receiver);
        if (err != ESP_OK)
            return err;
    }
    supla_channel_set_data(channel, NULL);
    if (state->mutex)
        vSemaphoreDelete(state->mutex);
    if (state->relay_mutex)
        vSemaphoreDelete(state->relay_mutex);
    free(state);
    return ESP_OK;
}
