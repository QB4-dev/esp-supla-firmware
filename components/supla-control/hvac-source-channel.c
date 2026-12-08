/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "hvac-source-channel.h"
#include "supla-hvac-source-internal.h"

#include <hvac-source-relay.h>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <stdlib.h>

#include <esp_log.h>
#include <esp_timer.h>

#define DEFAULT_POLL_INTERVAL_MS 1000

static const char *TAG = "HVAC_SOURCE_CHANNEL";

#define MICROSECONDS_PER_SECOND 1000000LL

struct hvac_source_thermostat {
    supla_channel_t               *channel;
    struct hvac_source_thermostat *next;
};

typedef struct hvac_source_channel hvac_source_channel_t;

struct hvac_source_channel {
    supla_hvac_source_channel_t    api;
    hvac_source_relay_t            output;
    supla_channel_t               *channel;
    struct hvac_source_thermostat *thermostats;
    uint32_t                       poll_interval_ms;
    uint64_t                       enable_delay_us;
    int64_t                        demand_started_us;
    esp_timer_handle_t             timer;
    SemaphoreHandle_t              mutex;
    bool                           enabled;
    bool                           enable_delay_pending;
    bool                           relay_state;
    bool                           relay_value_valid;
    bool                           reported_relay_state;
};

static const supla_hvac_source_backend_t hvac_source_channel_backend = {
    .move_thermostat = hvac_source_channel_move_thermostat,
};

static bool is_initialized_relay(const relay_t *relay)
{
    return relay && relay->initialized && relay->backend && relay->backend->set_state &&
           relay->backend->get_state;
}

static int hvac_source_channel_id(const hvac_source_channel_t *source)
{
    return source && source->channel ? supla_channel_get_assigned_number(source->channel) : -1;
}

static esp_err_t hvac_source_channel_publish_relay_state_locked(hvac_source_channel_t *source,
                                                                bool                   force)
{
    if (!force && source->relay_value_valid && source->reported_relay_state == source->relay_state)
        return ESP_OK;

    TRelayChannel_Value relay_value = { .hi = source->relay_state ? 1 : 0 };
    if (supla_channel_set_relay_value(source->channel, &relay_value) != SUPLA_RESULT_TRUE) {
        ESP_LOGE(TAG, "ch[%d]: failed to publish relay value", hvac_source_channel_id(source));
        return ESP_FAIL;
    }

    source->reported_relay_state = source->relay_state;
    source->relay_value_valid = true;
    return ESP_OK;
}

static esp_err_t hvac_source_channel_refresh_locked(hvac_source_channel_t *source)
{
    bool any_heating = false;

    for (struct hvac_source_thermostat *thermostat = source->thermostats; thermostat;
         thermostat = thermostat->next) {
        THVACValue value = {};
        int        rc = supla_channel_get_value(thermostat->channel, &value, sizeof(value));
        if (rc != SUPLA_RESULT_TRUE) {
            ESP_LOGE(TAG, "ch[%d]: failed to read thermostat channel %d value: %d",
                     hvac_source_channel_id(source),
                     supla_channel_get_assigned_number(thermostat->channel), rc);
            return ESP_FAIL;
        }
        any_heating |= (value.Flags & SUPLA_HVAC_VALUE_FLAG_HEATING) != 0;
    }

    if (any_heating && !source->relay_state && source->enable_delay_us > 0) {
        int64_t now_us = esp_timer_get_time();
        if (!source->enable_delay_pending) {
            source->enable_delay_pending = true;
            source->demand_started_us = now_us;
            return hvac_source_channel_publish_relay_state_locked(source, false);
        }
        if ((uint64_t)(now_us - source->demand_started_us) < source->enable_delay_us)
            return ESP_OK;
    } else {
        source->enable_delay_pending = false;
    }

    if (any_heating == source->relay_state)
        return hvac_source_channel_publish_relay_state_locked(source, false);

    source->enable_delay_pending = false;
    esp_err_t err = hvac_source_set_state(&source->output.source, any_heating);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "ch[%d]: failed to set relay: %s", hvac_source_channel_id(source),
                 esp_err_to_name(err));
        return err;
    }

    source->relay_state = any_heating;
    ESP_LOGI(TAG, "ch[%d]: relay %s", hvac_source_channel_id(source), any_heating ? "ON" : "OFF");
    return hvac_source_channel_publish_relay_state_locked(source, false);
}

static hvac_source_channel_t *hvac_source_channel_from_channel(supla_channel_t *channel)
{
    supla_channel_config_t config;

    if (!channel || supla_channel_get_config(channel, &config) != SUPLA_RESULT_TRUE ||
        config.type != SUPLA_CHANNELTYPE_RELAY ||
        config.default_function != SUPLA_CHANNELFNC_HEATORCOLDSOURCESWITCH ||
        !(config.supported_functions & SUPLA_BIT_FUNC_HEATORCOLDSOURCESWITCH))
        return NULL;

    hvac_source_channel_t *source = supla_channel_get_data(channel);
    return source && source->channel == channel ? source : NULL;
}

bool hvac_source_channel_is_valid(supla_channel_t *channel)
{
    return hvac_source_channel_from_channel(channel) != NULL;
}

static bool is_thermostat_channel(supla_channel_t *channel)
{
    supla_channel_config_t config;

    return channel && supla_channel_get_config(channel, &config) == SUPLA_RESULT_TRUE &&
           config.type == SUPLA_CHANNELTYPE_HVAC &&
           config.default_function == SUPLA_CHANNELFNC_HVAC_THERMOSTAT &&
           (config.supported_functions & SUPLA_BIT_FUNC_HVAC_THERMOSTAT);
}

static struct hvac_source_thermostat **find_thermostat_link(hvac_source_channel_t *source,
                                                            supla_channel_t *thermostat_channel)
{
    struct hvac_source_thermostat **link = &source->thermostats;

    while (*link && (*link)->channel != thermostat_channel)
        link = &(*link)->next;

    return link;
}

static void refresh_after_thermostat_move_locked(hvac_source_channel_t *source)
{
    if (source && source->enabled) {
        esp_err_t err = hvac_source_channel_refresh_locked(source);
        if (err != ESP_OK)
            ESP_LOGE(TAG, "ch[%d]: failed to refresh after thermostat reassignment: %s",
                     hvac_source_channel_id(source), esp_err_to_name(err));
    }
}

esp_err_t hvac_source_channel_move_thermostat(supla_channel_t *old_source_channel,
                                              supla_channel_t *new_source_channel,
                                              supla_channel_t *thermostat_channel)
{
    hvac_source_channel_t *old_source =
        old_source_channel ? hvac_source_channel_from_channel(old_source_channel) : NULL;
    hvac_source_channel_t *new_source =
        new_source_channel ? hvac_source_channel_from_channel(new_source_channel) : NULL;
    struct hvac_source_thermostat *new_link = NULL;
    supla_dev_t                   *device;

    if (!is_thermostat_channel(thermostat_channel) || (old_source_channel && !old_source) ||
        (new_source_channel && !new_source))
        return ESP_ERR_INVALID_ARG;

    device = supla_channel_get_assigned_device(thermostat_channel);
    if (!device ||
        (old_source_channel && supla_channel_get_assigned_device(old_source_channel) != device) ||
        (new_source_channel && supla_channel_get_assigned_device(new_source_channel) != device))
        return ESP_ERR_INVALID_STATE;
    if ((old_source && supla_channel_get_assigned_number(old_source->channel) < 0) ||
        (new_source && supla_channel_get_assigned_number(new_source->channel) < 0))
        return ESP_ERR_INVALID_STATE;
    if (old_source_channel == new_source_channel)
        return ESP_OK;
    if (old_source && new_source && old_source == new_source)
        return ESP_ERR_INVALID_STATE;

    if (new_source) {
        new_link = calloc(1, sizeof(*new_link));
        if (!new_link)
            return ESP_ERR_NO_MEM;
        new_link->channel = thermostat_channel;
    }

    hvac_source_channel_t *first_source = old_source;
    hvac_source_channel_t *second_source = new_source;
    if (first_source && second_source &&
        supla_channel_get_assigned_number(first_source->channel) >
            supla_channel_get_assigned_number(second_source->channel)) {
        first_source = new_source;
        second_source = old_source;
    }

    if (first_source && xSemaphoreTake(first_source->mutex, portMAX_DELAY) != pdTRUE) {
        free(new_link);
        return ESP_ERR_TIMEOUT;
    }
    if (second_source && xSemaphoreTake(second_source->mutex, portMAX_DELAY) != pdTRUE) {
        if (first_source)
            xSemaphoreGive(first_source->mutex);
        free(new_link);
        return ESP_ERR_TIMEOUT;
    }

    struct hvac_source_thermostat **old_link =
        old_source ? find_thermostat_link(old_source, thermostat_channel) : NULL;
    struct hvac_source_thermostat *existing_new =
        new_source ? *find_thermostat_link(new_source, thermostat_channel) : NULL;

    if (old_link && *old_link) {
        struct hvac_source_thermostat *moved = *old_link;
        *old_link = moved->next;
        if (new_source) {
            if (existing_new) {
                free(moved);
            } else {
                moved->next = new_source->thermostats;
                new_source->thermostats = moved;
                free(new_link);
                new_link = NULL;
            }
        } else {
            free(moved);
        }
    } else if (new_source && !existing_new) {
        new_link->next = new_source->thermostats;
        new_source->thermostats = new_link;
        new_link = NULL;
    }

    refresh_after_thermostat_move_locked(old_source);
    if (new_source != old_source)
        refresh_after_thermostat_move_locked(new_source);

    if (second_source)
        xSemaphoreGive(second_source->mutex);
    if (first_source)
        xSemaphoreGive(first_source->mutex);
    free(new_link);
    return ESP_OK;
}

static int hvac_source_channel_set_value(supla_channel_t          *channel,
                                         TSD_SuplaChannelNewValue *new_value)
{
    if (!channel || !new_value)
        return SUPLA_RESULT_FALSE;

    const TRelayChannel_Value *value = (const TRelayChannel_Value *)new_value->value;
    ESP_LOGI(TAG, "ch[%d] HVAC source set: %s", supla_channel_get_assigned_number(channel),
             value->hi ? "ON" : "OFF");
    return SUPLA_RESULT_TRUE;
}

static void hvac_source_channel_poll(void *arg)
{
    hvac_source_channel_t *source = arg;

    if (xSemaphoreTake(source->mutex, portMAX_DELAY) != pdTRUE) {
        ESP_LOGE(TAG, "ch[%d]: failed to lock source state", hvac_source_channel_id(source));
        return;
    }

    if (source->enabled) {
        esp_err_t err = hvac_source_channel_refresh_locked(source);
        if (err != ESP_OK)
            ESP_LOGE(TAG, "ch[%d]: failed to update relay: %s", hvac_source_channel_id(source),
                     esp_err_to_name(err));
    }

    xSemaphoreGive(source->mutex);
}

supla_channel_t *hvac_source_channel_create(supla_dev_t                             *dev,
                                            const struct hvac_source_channel_config *config)
{
    const supla_channel_config_t source_channel_config = {
        .type = SUPLA_CHANNELTYPE_RELAY,
        .supported_functions = SUPLA_BIT_FUNC_HEATORCOLDSOURCESWITCH,
        .default_function = SUPLA_CHANNELFNC_HEATORCOLDSOURCESWITCH,
        .default_caption = "HVAC-Source",
        .on_set_value = hvac_source_channel_set_value,
    };
    hvac_source_channel_t  *source;
    esp_timer_create_args_t timer_args = {
        .callback = hvac_source_channel_poll,
        .name = "hvac_source",
    };

    if (!dev || !config || !is_initialized_relay(config->relay)) {
        ESP_LOGE(TAG, "Invalid HVAC source configuration");
        return NULL;
    }

    source = calloc(1, sizeof(*source));
    if (!source) {
        ESP_LOGE(TAG, "Failed to allocate HVAC source state");
        return NULL;
    }

    source->mutex = xSemaphoreCreateMutex();
    if (!source->mutex) {
        ESP_LOGE(TAG, "Failed to create HVAC source mutex");
        free(source);
        return NULL;
    }

    source->poll_interval_ms = config->poll_interval_ms ? config->poll_interval_ms :
                                                          DEFAULT_POLL_INTERVAL_MS;
    source->enable_delay_us = (uint64_t)config->enable_delay_seconds * MICROSECONDS_PER_SECOND;
    timer_args.arg = source;

    esp_err_t err = hvac_source_relay_init(&source->output, config->relay);
    if (err == ESP_OK)
        err = hvac_source_set_state(&source->output.source, false);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to turn off physical relay: %s", esp_err_to_name(err));
        if (source->output.source.initialized) {
            esp_err_t cleanup_err = hvac_source_relay_deinit(&source->output);
            if (cleanup_err != ESP_OK)
                ESP_LOGE(TAG, "Failed to release physical relay source: %s",
                         esp_err_to_name(cleanup_err));
        }
        vSemaphoreDelete(source->mutex);
        free(source);
        return NULL;
    }

    err = esp_timer_create(&timer_args, &source->timer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create polling timer: %s", esp_err_to_name(err));
        esp_err_t cleanup_err = hvac_source_relay_deinit(&source->output);
        if (cleanup_err != ESP_OK)
            ESP_LOGE(TAG, "Failed to release physical relay source: %s",
                     esp_err_to_name(cleanup_err));
        vSemaphoreDelete(source->mutex);
        free(source);
        return NULL;
    }

    supla_channel_t *channel = supla_channel_create(&source_channel_config);
    if (!channel) {
        ESP_LOGE(TAG, "Failed to create HVAC source SUPLA channel");
        esp_timer_delete(source->timer);
        esp_err_t cleanup_err = hvac_source_relay_deinit(&source->output);
        if (cleanup_err != ESP_OK)
            ESP_LOGE(TAG, "Failed to release physical relay source: %s",
                     esp_err_to_name(cleanup_err));
        vSemaphoreDelete(source->mutex);
        free(source);
        return NULL;
    }

    source->channel = channel;
    supla_hvac_source_register(channel, &source->api, &hvac_source_channel_backend);
    if (supla_dev_add_channel(dev, channel) != SUPLA_RESULT_TRUE) {
        ESP_LOGE(TAG, "ch[%d]: failed to register SUPLA channel",
                 supla_channel_get_assigned_number(channel));
        supla_channel_set_data(channel, NULL);
        supla_channel_free(channel);
        esp_timer_delete(source->timer);
        esp_err_t cleanup_err = hvac_source_relay_deinit(&source->output);
        if (cleanup_err != ESP_OK)
            ESP_LOGE(TAG, "Failed to release physical relay source: %s",
                     esp_err_to_name(cleanup_err));
        vSemaphoreDelete(source->mutex);
        free(source);
        return NULL;
    }

    return channel;
}

esp_err_t hvac_source_channel_set_enabled(supla_channel_t *source_channel, bool enabled)
{
    hvac_source_channel_t *source = hvac_source_channel_from_channel(source_channel);
    esp_err_t              err = ESP_OK;
    bool                   state_changed;

    if (!source)
        return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(source->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    state_changed = source->enabled != enabled;
    if (source->enabled == enabled && enabled) {
        xSemaphoreGive(source->mutex);
        return ESP_OK;
    }

    if (!enabled) {
        source->enabled = false;
        source->enable_delay_pending = false;
        esp_err_t stop_err = esp_timer_stop(source->timer);
        if (stop_err == ESP_ERR_INVALID_STATE)
            stop_err = ESP_OK;
        if (stop_err != ESP_OK)
            ESP_LOGE(TAG, "ch[%d]: failed to stop polling timer: %s",
                     hvac_source_channel_id(source), esp_err_to_name(stop_err));
        esp_err_t relay_err = hvac_source_set_state(&source->output.source, false);
        if (relay_err == ESP_OK) {
            if (source->relay_state)
                ESP_LOGI(TAG, "ch[%d]: relay OFF", hvac_source_channel_id(source));
            source->relay_state = false;
        } else {
            ESP_LOGE(TAG, "ch[%d]: failed to turn off relay: %s", hvac_source_channel_id(source),
                     esp_err_to_name(relay_err));
        }
        esp_err_t publish_err = relay_err == ESP_OK ?
                                    hvac_source_channel_publish_relay_state_locked(source, true) :
                                    ESP_OK;
        err = stop_err != ESP_OK ? stop_err : (relay_err != ESP_OK ? relay_err : publish_err);
    } else {
        source->enabled = true;
        source->relay_value_valid = false;
        err = hvac_source_channel_refresh_locked(source);
        if (err == ESP_OK)
            err =
                esp_timer_start_periodic(source->timer, (uint64_t)source->poll_interval_ms * 1000);
        if (err != ESP_OK) {
            source->enabled = false;
            source->enable_delay_pending = false;
            esp_timer_stop(source->timer);
            esp_err_t relay_err = hvac_source_set_state(&source->output.source, false);
            if (relay_err == ESP_OK) {
                source->relay_state = false;
                esp_err_t publish_err =
                    hvac_source_channel_publish_relay_state_locked(source, true);
                if (publish_err != ESP_OK)
                    ESP_LOGE(TAG, "ch[%d]: failed to publish disabled relay state: %s",
                             hvac_source_channel_id(source), esp_err_to_name(publish_err));
            } else {
                ESP_LOGE(TAG, "ch[%d]: failed to turn off relay: %s",
                         hvac_source_channel_id(source), esp_err_to_name(relay_err));
            }
        }
    }

    if (err == ESP_OK && state_changed)
        ESP_LOGI(TAG, "ch[%d]: polling %s", hvac_source_channel_id(source),
                 enabled ? "enabled" : "disabled");

    xSemaphoreGive(source->mutex);
    return err;
}

esp_err_t hvac_source_channel_delete(supla_channel_t *source_channel)
{
    hvac_source_channel_t *source = hvac_source_channel_from_channel(source_channel);
    if (!source)
        return ESP_ERR_INVALID_ARG;

    if (xSemaphoreTake(source->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    bool has_thermostats = source->thermostats != NULL;
    xSemaphoreGive(source->mutex);
    if (has_thermostats)
        return ESP_ERR_INVALID_STATE;

    esp_err_t err = hvac_source_channel_set_enabled(source_channel, false);
    if (err != ESP_OK)
        return err;

    err = esp_timer_delete(source->timer);
    if (err != ESP_OK)
        return err;

    err = hvac_source_relay_deinit(&source->output);
    if (err != ESP_OK)
        return err;

    supla_channel_set_data(source_channel, NULL);
    vSemaphoreDelete(source->mutex);
    free(source);
    return ESP_OK;
}
