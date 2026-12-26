/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/dimmer-channel.h"
#include <stdlib.h>
#include <esp_log.h>
#include <esp_timer.h>

struct dimmer_channel_data {
    const rgbw_t      *light;
    uint8_t            brightness;
    uint8_t            base_brightness;
    esp_timer_handle_t timer;
};

static void deferred_fade_out(void *ch)
{
    TSD_SuplaChannelNewValue    new_value = {};
    TRGBW_Value                *rgbw = (TRGBW_Value *)&new_value.value;
    struct dimmer_channel_data *data = supla_channel_get_data(ch);
    rgbw->brightness = data->base_brightness;
    dimmer_set_brightness(ch, &new_value);
}

int dimmer_set_brightness(supla_channel_t *ch, TSD_SuplaChannelNewValue *new_value)
{
    struct dimmer_channel_data *data = supla_channel_get_data(ch);
    TRGBW_Value                *rgbw = (TRGBW_Value *)new_value->value;
    rgbw_value_t                value = { .mode = RGBW_DIMMER, .brightness = rgbw->brightness };
    esp_err_t                   err = rgbw_set(data->light, &value);
    if (err != ESP_OK) {
        ESP_LOGE("dimmer", "set failed: %d", err);
        return SUPLA_RESULT_FALSE;
    }
    data->brightness = rgbw->brightness;

    esp_timer_stop(data->timer);

    if (new_value->DurationMS)
        esp_timer_start_once(data->timer, new_value->DurationMS * 1000);

    return supla_channel_set_rgbw_value(ch, rgbw);
}

int dimmer_get_brightness(supla_channel_t *ch, uint8_t *brightness)
{
    struct dimmer_channel_data *data = supla_channel_get_data(ch);

    if (brightness) {
        *brightness = data->brightness;
        return ESP_OK;
    }
    return ESP_ERR_INVALID_ARG;
}

int dimmer_set_base_brightness(supla_channel_t *ch, TSD_SuplaChannelNewValue *new_value)
{
    struct dimmer_channel_data *data = supla_channel_get_data(ch);
    TRGBW_Value                *rgbw = (TRGBW_Value *)new_value->value;
    int result = dimmer_set_brightness(ch, new_value);
    if (result == SUPLA_RESULT_TRUE)
        data->base_brightness = rgbw->brightness;
    return result;
}

int dimmer_get_base_brightness(supla_channel_t *ch, uint8_t *brightness)
{
    struct dimmer_channel_data *data = supla_channel_get_data(ch);

    if (brightness) {
        *brightness = data->base_brightness;
        return ESP_OK;
    }
    return ESP_ERR_INVALID_ARG;
}

supla_channel_t *dimmer_channel_create(const rgbw_t *light)
{
    if (!light || !light->backend)
        return NULL;
    supla_channel_config_t dimmer_channel_config = {
        .type = SUPLA_CHANNELTYPE_DIMMER,
        .supported_functions = SUPLA_BIT_FUNC_STAIRCASETIMER,
        .default_function = SUPLA_CHANNELFNC_DIMMER,
        .flags = SUPLA_CHANNEL_FLAG_CHANNELSTATE | SUPLA_CHANNEL_FLAG_COUNTDOWN_TIMER_SUPPORTED,
        .on_set_value = dimmer_set_base_brightness
    };
    esp_timer_create_args_t timer_args = {
        .name = "dimmer-off",
        .dispatch_method = ESP_TIMER_TASK,
        .callback = deferred_fade_out,
    };
    struct dimmer_channel_data *data;

    supla_channel_t *ch = supla_channel_create(&dimmer_channel_config);
    if (!ch)
        return NULL;

    data = calloc(1, sizeof(struct dimmer_channel_data));
    if (!data) {
        supla_channel_free(ch);
        return NULL;
    }

    data->light = light;
    supla_channel_set_data(ch, data);
    timer_args.arg = ch;
    if (esp_timer_create(&timer_args, &data->timer) != ESP_OK) {
        free(data);
        supla_channel_free(ch);
        return NULL;
    }
    return ch;
}
