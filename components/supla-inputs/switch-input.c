/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/generic-input.h"

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <stdlib.h>
#include <string.h>
#include <esp_timer.h>
#include <esp_log.h>

#define INPUT_POLL_INTERVAL_US 100000 //100ms

struct switch_input_data {
    struct generic_input_config config;

    bool               stable_level;
    uint8_t            debounce_count;
    esp_timer_handle_t timer;
    TickType_t         init_tick;
    bool               hold;
    bool               read_failed;
};

static void switch_input_poll(void *arg)
{
    supla_channel_t          *ch = arg;
    supla_channel_config_t    ch_config;
    bool                      raw_level;
    TickType_t                tick = xTaskGetTickCount();
    input_event_t             event;
    struct switch_input_data *data = supla_channel_get_data(ch);

    esp_err_t err = input_read(data->config.input, &raw_level);
    if (err != ESP_OK) {
        if (!data->read_failed)
            ESP_LOGE("generic-input", "pin %d read failed: %d", data->config.id, err);
        data->read_failed = true;
        data->debounce_count = 0;
        return;
    }
    data->read_failed = false;

    bool previous = data->stable_level;
    if (raw_level != previous) {
        data->debounce_count++;
        if (data->debounce_count >= data->config.filter_samples) {
            data->stable_level = raw_level;
            data->debounce_count = 0;
        }
    } else {
        data->debounce_count = 0;
    }
    bool active = data->stable_level == data->config.active_level;
    if (data->stable_level != previous) {
        event = active ? INPUT_EVENT_INIT : INPUT_EVENT_DONE;
        data->init_tick = tick;
        data->hold = false;
    } else if (active && !data->hold &&
               (tick - data->init_tick) > pdMS_TO_TICKS(data->config.hold_time_ms)) {
        event = INPUT_EVENT_HOLD;
        data->hold = true;
    } else {
        return;
    }

    unsigned int action = event == INPUT_EVENT_HOLD ? SUPLA_ACTION_CAP_HOLD :
                          active ? SUPLA_ACTION_CAP_TURN_ON : SUPLA_ACTION_CAP_TURN_OFF;
    supla_channel_get_config(ch, &ch_config);
    if (ch_config.action_trigger_caps & action)
        supla_channel_emit_action(ch, action);
    data->config.on_event_cb(data->config.id, event, data->config.arg);
}

supla_channel_t *supla_switch_input_create(const struct generic_input_config *config)
{
    if (!config || !config->input || !config->on_event_cb)
        return NULL;

    supla_channel_config_t at_channel_config = {
        .type = SUPLA_CHANNELTYPE_ACTIONTRIGGER,
        .supported_functions = SUPLA_CHANNELFNC_ACTIONTRIGGER,
        .default_function = SUPLA_CHANNELFNC_ACTIONTRIGGER,
        .action_trigger_caps = config->action_trigger_caps,
        .action_trigger_related_channel = config->related_channel
    };

    esp_timer_create_args_t timer_args = {
        .name = "generic-input",
        .dispatch_method = ESP_TIMER_TASK,
        .callback = switch_input_poll,
    };
    struct switch_input_data *data;

    bool      initial_level;
    esp_err_t err = input_read(config->input, &initial_level);
    if (err != ESP_OK) {
        ESP_LOGE("generic-input", "pin %d init failed: %d", config->id, err);
        return NULL;
    }

    supla_channel_t *ch = supla_channel_create(&at_channel_config);
    if (!ch) {
        return NULL;
    }

    data = calloc(1, sizeof(struct switch_input_data));
    if (!data) {
        supla_channel_free(ch);
        return NULL;
    }

    data->config = *config;
    data->config.hold_time_ms = config->hold_time_ms ? config->hold_time_ms : 3000;
    supla_channel_set_data(ch, data);

    data->stable_level = initial_level;
    data->init_tick = xTaskGetTickCount();

    timer_args.arg = ch;
    err = esp_timer_create(&timer_args, &data->timer);
    if (err == ESP_OK)
        err = esp_timer_start_periodic(data->timer, INPUT_POLL_INTERVAL_US);
    if (err != ESP_OK) {
        ESP_LOGE("generic-input", "timer init failed: %d", err);
        if (data->timer)
            esp_timer_delete(data->timer);
        free(data);
        supla_channel_free(ch);
        return NULL;
    }
    return ch;
}
