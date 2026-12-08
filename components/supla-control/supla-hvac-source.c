/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "supla-hvac-source-internal.h"

#include <esp_log.h>
#include <libsupla/device.h>

static const char *TAG = "HVAC_SOURCE";

static supla_hvac_source_channel_t *supla_hvac_source_from_channel(supla_channel_t *channel)
{
    supla_channel_config_t config;

    if (!channel || supla_channel_get_config(channel, &config) != SUPLA_RESULT_TRUE ||
        config.type != SUPLA_CHANNELTYPE_RELAY ||
        config.default_function != SUPLA_CHANNELFNC_HEATORCOLDSOURCESWITCH ||
        !(config.supported_functions & SUPLA_BIT_FUNC_HEATORCOLDSOURCESWITCH))
        return NULL;

    supla_hvac_source_channel_t *source = supla_channel_get_data(channel);
    return source && source->magic == SUPLA_HVAC_SOURCE_MAGIC && source->channel == channel &&
                   source->backend && source->backend->move_thermostat ?
               source :
               NULL;
}

bool supla_hvac_source_is_valid(supla_channel_t *channel)
{
    return supla_hvac_source_from_channel(channel) != NULL;
}

void supla_hvac_source_register(supla_channel_t *channel, supla_hvac_source_channel_t *source,
                                const supla_hvac_source_backend_t *backend)
{
    source->magic = SUPLA_HVAC_SOURCE_MAGIC;
    source->channel = channel;
    source->backend = backend;
    supla_channel_set_data(channel, source);
}

esp_err_t supla_hvac_source_move_thermostat(supla_channel_t *old_source_channel,
                                            supla_channel_t *new_source_channel,
                                            supla_channel_t *thermostat_channel)
{
    supla_hvac_source_channel_t *old_source =
        old_source_channel ? supla_hvac_source_from_channel(old_source_channel) : NULL;
    supla_hvac_source_channel_t *new_source =
        new_source_channel ? supla_hvac_source_from_channel(new_source_channel) : NULL;

    if ((old_source_channel && !old_source) || (new_source_channel && !new_source))
        return ESP_ERR_INVALID_ARG;
    if (old_source_channel == new_source_channel || (!old_source && !new_source))
        return ESP_OK;

    if (!old_source || !new_source || old_source->backend == new_source->backend)
        return (old_source ? old_source : new_source)
            ->backend->move_thermostat(old_source_channel, new_source_channel, thermostat_channel);

    esp_err_t err =
        old_source->backend->move_thermostat(old_source_channel, NULL, thermostat_channel);
    if (err != ESP_OK)
        return err;

    err = new_source->backend->move_thermostat(NULL, new_source_channel, thermostat_channel);
    if (err != ESP_OK) {
        esp_err_t rollback_err =
            old_source->backend->move_thermostat(NULL, old_source_channel, thermostat_channel);
        if (rollback_err != ESP_OK)
            ESP_LOGE(TAG, "Failed to restore thermostat source after reassignment failure: %s",
                     esp_err_to_name(rollback_err));
    }
    return err;
}
