/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/relay-channel.h"
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#include <esp_log.h>
#include <esp_timer.h>
#include <esp-supla.h>
#include <relay.h>

static const char *TAG = "RELAY-CH";

struct relay_nvs_state {
    int active_func;
    union {
        TChannelConfig_PowerSwitch    pwr_switch_conf;
        TChannelConfig_StaircaseTimer staircase_conf;
    };
};

struct relay_channel_data {
    relay_t                 *relay;
    relay_state_changed_cb_t on_state_changed;
    void                    *callback_context;
    esp_timer_handle_t       timer;
    uint32_t                 mseconds_left;
    struct relay_nvs_state   nvs_state;
};

static int supla_relay_channel_init(supla_channel_t *ch)
{
    struct relay_channel_data *data = supla_channel_get_data(ch);
    const int                  ch_num = supla_channel_get_assigned_number(ch);
    esp_err_t                  rc;

    ESP_LOGI(TAG, "ch[%d] init", ch_num);
    rc = supla_esp_nvs_channel_state_restore(ch, &data->nvs_state, sizeof(data->nvs_state));
    if (rc == ESP_OK) {
        ESP_LOGI(TAG, "ch[%d] nvs read OK:func=%d", ch_num, data->nvs_state.active_func);
        supla_channel_set_active_function(ch, data->nvs_state.active_func);
    }
    return SUPLA_RESULTCODE_TRUE;
}

static int supla_srv_relay_config(supla_channel_t *ch, TSD_ChannelConfig *config)
{
    struct relay_channel_data *data = supla_channel_get_data(ch);
    ESP_LOGI(TAG, "ch[%d] got config fn=%d", config->ChannelNumber, config->Func);

    switch (config->Func) {
    case SUPLA_CHANNELFNC_CONTROLLINGTHEGATEWAYLOCK:
    case SUPLA_CHANNELFNC_CONTROLLINGTHEDOORLOCK: {
        if (config->ConfigType == SUPLA_CONFIG_TYPE_DEFAULT && config->ConfigSize > 0) {
        }
    } break;
    case SUPLA_CHANNELFNC_CONTROLLINGTHEGATE:
    case SUPLA_CHANNELFNC_CONTROLLINGTHEGARAGEDOOR: {
        if (config->ConfigType == SUPLA_CONFIG_TYPE_DEFAULT && config->ConfigSize > 0) {
        }
    } break;
    case SUPLA_CHANNELFNC_POWERSWITCH:
    case SUPLA_CHANNELFNC_LIGHTSWITCH: {
        if (config->ConfigType == SUPLA_CONFIG_TYPE_DEFAULT && config->ConfigSize > 0) {
            TChannelConfig_PowerSwitch *switch_conf = (TChannelConfig_PowerSwitch *)config->Config;
            ESP_LOGI(TAG, "power switch config: oc-max %d oc-tresh %d",
                     switch_conf->OvercurrentMaxAllowed, switch_conf->OvercurrentThreshold);

            data->nvs_state.active_func = config->Func;
            data->nvs_state.pwr_switch_conf = *switch_conf;
            supla_esp_nvs_channel_state_store(ch, &data->nvs_state, sizeof(data->nvs_state));
        }
    } break;
    case SUPLA_CHANNELFNC_STAIRCASETIMER: {
        if (config->ConfigType == SUPLA_CONFIG_TYPE_DEFAULT && config->ConfigSize > 0) {
            TChannelConfig_StaircaseTimer *staircase_conf =
                (TChannelConfig_StaircaseTimer *)config->Config;
            ESP_LOGI(TAG, "staircase config: %dms", staircase_conf->TimeMS);

            data->nvs_state.active_func = config->Func;
            data->nvs_state.staircase_conf = *staircase_conf;
            supla_esp_nvs_channel_state_store(ch, &data->nvs_state, sizeof(data->nvs_state));
        }
    } break;
    default:
        break;
    }
    return ESP_OK;
}

static int supla_relay_channel_set(supla_channel_t *ch, TSD_SuplaChannelNewValue *new_value)
{
    TRelayChannel_Value       *relay_val;
    TTimerState_ExtendedValue  timer_state = {};
    int                        ch_num;
    struct relay_channel_data *data;
    int                        rc;

    if (!ch || !new_value)
        return ESP_ERR_INVALID_ARG;
    data = supla_channel_get_data(ch);
    if (!data)
        return ESP_ERR_INVALID_ARG;
    relay_val = (TRelayChannel_Value *)new_value->value;
    ch_num = supla_channel_get_assigned_number(ch);

    rc = relay_set_state(data->relay, relay_val->hi != 0);
    if (rc != ESP_OK)
        return rc;

    if (data->on_state_changed)
        data->on_state_changed(data->callback_context, relay_val->hi != 0);

    esp_timer_stop(data->timer);
    data->mseconds_left = relay_val->hi ? (new_value->DurationMS) : 0;
    if (data->mseconds_left) {
        esp_timer_start_periodic(data->timer, 100 * 1000);
    } else {
        supla_channel_set_timer_state_extvalue(ch, &timer_state);
    }

    if (data->mseconds_left) {
        ESP_LOGI(TAG, "ch[%d] set %s for %" PRIu32 "ms", ch_num, relay_val->hi ? "ON" : "OFF",
                 data->mseconds_left);
    } else {
        ESP_LOGI(TAG, "ch[%d] set %s", ch_num, relay_val->hi ? "ON" : "OFF");
    }
    return supla_channel_set_relay_value(ch, relay_val);
}

static void countdown_timer_event(void *ch)
{
    TSD_SuplaChannelNewValue   zero_value = {};
    TTimerState_ExtendedValue  timer_state = {};
    struct relay_channel_data *data = supla_channel_get_data(ch);

    data->mseconds_left -= 100;
    timer_state.RemainingTimeMs = data->mseconds_left;

    if (data->mseconds_left > 0) {
        supla_channel_set_timer_state_extvalue(ch, &timer_state);
    } else {
        supla_relay_channel_set(ch, &zero_value);
    }
}

supla_channel_t *supla_relay_channel_create(const struct relay_channel_config *config)
{
    supla_channel_config_t  supla_channel_config;
    esp_timer_create_args_t timer_args = {
        .name = "relay-off",
        .dispatch_method = ESP_TIMER_TASK,
        .callback = countdown_timer_event,
    };
    struct relay_channel_data *data;
    supla_channel_t           *ch;
    esp_err_t                  rc;

    if (!config)
        return NULL;
    if (!config->relay) {
        ESP_LOGE(TAG, "Relay channel requires an initialized relay instance");
        return NULL;
    }

    if ((config->supported_functions | RELAY_CH_SUPPORTED_FUNC_BITS) !=
        RELAY_CH_SUPPORTED_FUNC_BITS) {
        ESP_LOGE(TAG, " supported_functions conflict %x != %x", config->supported_functions,
                 RELAY_CH_SUPPORTED_FUNC_BITS);
        return NULL;
    }

    switch (config->default_function) {
    case SUPLA_CHANNELFNC_CONTROLLINGTHEGATEWAYLOCK:
    case SUPLA_CHANNELFNC_CONTROLLINGTHEDOORLOCK:
    case SUPLA_CHANNELFNC_CONTROLLINGTHEGATE:
    case SUPLA_CHANNELFNC_CONTROLLINGTHEGARAGEDOOR:
    case SUPLA_CHANNELFNC_POWERSWITCH:
    case SUPLA_CHANNELFNC_LIGHTSWITCH:
    case SUPLA_CHANNELFNC_STAIRCASETIMER:
        break;
    default:
        ESP_LOGE(TAG, "channel default_function %d not supported", config->default_function);
        return NULL;
    }

    supla_channel_config = (supla_channel_config_t){
        .type = SUPLA_CHANNELTYPE_RELAY,
        .supported_functions = config->supported_functions,
        .default_function = config->default_function,
        .flags = SUPLA_CHANNEL_FLAG_CHANNELSTATE | SUPLA_CHANNEL_FLAG_COUNTDOWN_TIMER_SUPPORTED,
        .on_channel_init = supla_relay_channel_init,
        .on_set_value = supla_relay_channel_set,
        .on_config_recv = supla_srv_relay_config,
    };

    ch = supla_channel_create(&supla_channel_config);
    if (!ch)
        return NULL;

    data = calloc(1, sizeof(struct relay_channel_data));
    if (!data) {
        supla_channel_free(ch);
        return NULL;
    }

    supla_channel_set_data(ch, data);
    data->on_state_changed = config->on_state_changed;
    data->callback_context = config->callback_context;

    bool relay_state;
    rc = relay_get_state(config->relay, &relay_state);
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "Configured relay is not initialized or cannot be read: %s",
                 esp_err_to_name(rc));
        free(data);
        supla_channel_free(ch);
        return NULL;
    }
    data->relay = config->relay;

    timer_args.arg = ch;
    rc = esp_timer_create(&timer_args, &data->timer);
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create relay timer: %s", esp_err_to_name(rc));
        free(data);
        supla_channel_free(ch);
        return NULL;
    }
    return ch;
}

int supla_relay_channel_delete(supla_channel_t *ch)
{
    struct relay_channel_data *data;
    if (!ch)
        return ESP_ERR_INVALID_ARG;

    data = supla_channel_get_data(ch);
    if (!data)
        return supla_channel_free(ch);

    esp_timer_stop(data->timer);
    esp_timer_delete(data->timer);
    free(data);
    return supla_channel_free(ch);
}

int supla_relay_channel_get_state(supla_channel_t *ch)
{
    struct relay_channel_data *data;
    bool                       is_on;
    int                        rc;

    if (!ch)
        return -1;
    data = supla_channel_get_data(ch);
    if (!data)
        return -1;

    rc = relay_get_state(data->relay, &is_on);
    return rc == ESP_OK ? (is_on ? 1 : 0) : -1;
}

int supla_relay_channel_set_local(supla_channel_t *ch, TRelayChannel_Value *relay_value)
{
    int                        active_function;
    struct relay_channel_data *data;
    TSD_SuplaChannelNewValue   new_value = {};

    if (!ch || !relay_value)
        return ESP_ERR_INVALID_ARG;
    data = supla_channel_get_data(ch);
    if (!data)
        return ESP_ERR_INVALID_ARG;

    supla_channel_get_active_function(ch, &active_function);

    memcpy(&new_value.value, relay_value, sizeof(TRelayChannel_Value));
    if (active_function == SUPLA_CHANNELFNC_STAIRCASETIMER && relay_value->hi)
        new_value.DurationMS = data->nvs_state.staircase_conf.TimeMS;

    return supla_relay_channel_set(ch, &new_value);
}
