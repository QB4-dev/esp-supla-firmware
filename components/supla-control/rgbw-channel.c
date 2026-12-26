/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/rgbw-channel.h"
#include <stdlib.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <esp-supla.h>

static const char *TAG = "RGBW-CH";

struct rgbw_channel_data {
    const rgbw_t      *light;
    int                active_func;
    unsigned int       supported;
    SemaphoreHandle_t  mutex;
    esp_timer_handle_t timer;
    rgbw_value_t       current, target;
    bool               write_failed;
};

static esp_err_t select_function(struct rgbw_channel_data *data, int function)
{
    rgbw_mode_t  mode;
    unsigned int bit;
    switch (function) {
    case SUPLA_CHANNELFNC_DIMMER:
        mode = RGBW_DIMMER;
        bit = SUPLA_RGBW_BIT_FUNC_DIMMER;
        break;
    case SUPLA_CHANNELFNC_RGBLIGHTING:
        mode = RGBW_RGB;
        bit = SUPLA_RGBW_BIT_FUNC_RGB_LIGHTING;
        break;
    case SUPLA_CHANNELFNC_DIMMERANDRGBLIGHTING:
        mode = RGBW_RGB_WHITE;
        bit = SUPLA_RGBW_BIT_FUNC_DIMMER_AND_RGB_LIGHTING;
        break;
    case SUPLA_CHANNELFNC_DIMMER_CCT:
        mode = RGBW_CCT;
        bit = SUPLA_RGBW_BIT_FUNC_DIMMER_CCT;
        break;
    case SUPLA_CHANNELFNC_DIMMER_CCT_AND_RGB:
        mode = RGBW_RGB_CCT;
        bit = SUPLA_RGBW_BIT_FUNC_DIMMER_CCT_AND_RGB;
        break;
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (!(data->supported & bit))
        return ESP_ERR_NOT_SUPPORTED;
    if (!xSemaphoreTake(data->mutex, pdMS_TO_TICKS(1000)))
        return ESP_ERR_TIMEOUT;
    data->active_func = function;
    data->target.mode = mode;
    xSemaphoreGive(data->mutex);
    return ESP_OK;
}

static int rgbw_channel_init(supla_channel_t *ch)
{
    struct rgbw_channel_data *data = supla_channel_get_data(ch);
    int                       function;
    if (supla_esp_nvs_channel_state_restore(ch, &function, sizeof(function)) == ESP_OK &&
        select_function(data, function) == ESP_OK)
        supla_channel_set_active_function(ch, function);
    return SUPLA_RESULTCODE_TRUE;
}

static int rgbw_channel_on_cfg_recv(supla_channel_t *ch, TSD_ChannelConfig *config)
{
    struct rgbw_channel_data *data = supla_channel_get_data(ch);
    esp_err_t                 err = select_function(data, config->Func);
    if (err != ESP_OK)
        return err;
    return supla_esp_nvs_channel_state_store(ch, &data->active_func, sizeof(data->active_func));
}

static uint8_t step(uint8_t value, uint8_t target, int delta)
{
    if (target > value + delta)
        return value + delta;
    if (target < value - delta)
        return value - delta;
    return target;
}

static void fade_tick(void *arg)
{
    struct rgbw_channel_data *data = arg;
    if (!xSemaphoreTake(data->mutex, 0))
        return;
    rgbw_value_t       *v = &data->current;
    const rgbw_value_t *t = &data->target;
    v->mode = t->mode;
    v->brightness = step(v->brightness, t->brightness, 1);
    v->color_brightness = step(v->color_brightness, t->color_brightness, 1);
    v->red = step(v->red, t->red, 5);
    v->green = step(v->green, t->green, 5);
    v->blue = step(v->blue, t->blue, 5);
    v->temperature = step(v->temperature, t->temperature, 5);
    rgbw_value_t value = *v;
    xSemaphoreGive(data->mutex);

    esp_err_t err = rgbw_set(data->light, &value);
    if (err != ESP_OK && !data->write_failed)
        ESP_LOGE(TAG, "light update failed: %d", err);
    data->write_failed = err != ESP_OK;
}

int rgbw_channel_set_value(supla_channel_t *ch, TSD_SuplaChannelNewValue *new_value)
{
    if (!ch || !new_value)
        return SUPLA_RESULT_FALSE;
    struct rgbw_channel_data *data = supla_channel_get_data(ch);
    TRGBW_Value              *rgbw = (TRGBW_Value *)new_value->value;
    if (!xSemaphoreTake(data->mutex, pdMS_TO_TICKS(1000)))
        return SUPLA_RESULT_FALSE;
    rgbw_value_t value = {
        .mode = data->target.mode,
        .brightness = rgbw->brightness,
        .color_brightness = rgbw->colorBrightness,
        .red = rgbw->R,
        .green = rgbw->G,
        .blue = rgbw->B,
        .temperature = rgbw->whiteTemperature,
    };
    if (rgbw_validate(&value) != ESP_OK) {
        xSemaphoreGive(data->mutex);
        ESP_LOGE(TAG, "invalid light value");
        return SUPLA_RESULT_FALSE;
    }
    data->target = value;
    xSemaphoreGive(data->mutex);
    if (!data->timer && rgbw_set(data->light, &value) != ESP_OK)
        return SUPLA_RESULT_FALSE;
    return supla_channel_set_rgbw_value(ch, rgbw);
}

supla_channel_t *cct_channel_create(const cct_t *cct)
{
    if (!cct)
        return NULL;
    const struct rgbw_channel_config config = {
        .light = &cct->light,
        .supported_functions = SUPLA_RGBW_BIT_FUNC_DIMMER | SUPLA_RGBW_BIT_FUNC_DIMMER_CCT,
        .default_function = SUPLA_CHANNELFNC_DIMMER_CCT,
    };
    return rgbw_channel_create(&config);
}

supla_channel_t *rgbw_channel_create(const struct rgbw_channel_config *config)
{
    if (!config || !config->light || !config->light->backend)
        return NULL;
    bool                   fixed = config->supported_functions == SUPLA_RGBW_BIT_FUNC_DIMMER;
    supla_channel_config_t conf = {
        .type = SUPLA_CHANNELTYPE_DIMMER,
        .supported_functions = config->supported_functions,
        .default_function = config->default_function,
        .default_caption = config->caption,
        .flags = SUPLA_CHANNEL_FLAG_CHANNELSTATE,
        .on_channel_init = fixed ? NULL : rgbw_channel_init,
        .on_set_value = rgbw_channel_set_value,
        .on_config_recv = fixed ? NULL : rgbw_channel_on_cfg_recv,
    };
    if (config->rgbw_commands)
        conf.flags |= SUPLA_CHANNEL_FLAG_RGBW_COMMANDS_SUPPORTED;
    struct rgbw_channel_data *data = calloc(1, sizeof(*data));
    if (!data)
        return NULL;
    data->light = config->light;
    data->supported = config->supported_functions;
    data->mutex = xSemaphoreCreateMutex();
    supla_channel_t *ch = NULL;
    if (!data->mutex || select_function(data, config->default_function) != ESP_OK)
        goto fail;
    ch = supla_channel_create(&conf);
    if (!ch)
        goto fail;
    supla_channel_set_data(ch, data);
    if (config->software_fade) {
        esp_timer_create_args_t args = {
            .name = "rgb-fade",
            .dispatch_method = ESP_TIMER_TASK,
            .callback = fade_tick,
            .arg = data,
        };
        if (esp_timer_create(&args, &data->timer) != ESP_OK ||
            esp_timer_start_periodic(data->timer, 10000) != ESP_OK)
            goto fail;
    }
    return ch;
fail:
    ESP_LOGE(TAG, "channel initialization failed");
    if (data->timer)
        esp_timer_delete(data->timer);
    if (ch)
        supla_channel_free(ch);
    if (data->mutex)
        vSemaphoreDelete(data->mutex);
    free(data);
    return NULL;
}
