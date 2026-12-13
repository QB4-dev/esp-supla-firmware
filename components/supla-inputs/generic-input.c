/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include <generic-input.h>
#include <stdlib.h>
#include <string.h>
#include <esp_timer.h>
#include <esp_log.h>

#define EXP_POLL_INTERVAL_US 100000 //100ms
#define DEAD_TIME_US 100000         //100ms
#define BUF_RESET_TIME_US 500000    //500ms
#define CLICK_EVENTS_MAX 5
#define CLICK_MIN_DEFAULT_MS 100 //ms
#define CLICK_MAX_DEFAULT_MS 400 //ms
#define HOLD_DEFAULT_MS 800      //ms

struct input_data {
    gpio_num_t         gpio;
    uint8_t            pin_level;
    uint8_t            active_level;
    uint8_t            hold_sent;
    esp_timer_handle_t timer;
    uint32_t           init_time;
    uint32_t           idle_time;
    uint32_t           click_min_time_ms;
    uint32_t           click_max_time_ms;
    uint32_t           hold_time_us;
    uint32_t           buf[CLICK_EVENTS_MAX];
    uint8_t            ev_num;
    on_input_calback_t on_detect_cb;
    void              *cb_arg;
};

static uint32_t resolve_input_time(uint32_t value, uint32_t default_value)
{
    return value ? value : default_value;
}

static inline int is_active_level(const struct input_data *data, int level)
{
    return (level == (int)data->active_level);
}

static void reset_click_buffer(struct input_data *data)
{
    memset(data->buf, 0, sizeof(data->buf));
    data->ev_num = 0;
}

static void input_poll(void *arg)
{
    supla_channel_t       *ch = arg;
    supla_channel_config_t ch_config;
    int                    valid_clicks;
    uint32_t               press_time;
    struct input_data     *data;

    const int click_actions[CLICK_EVENTS_MAX + 1] = {
        [1] = SUPLA_ACTION_CAP_SHORT_PRESS_x1,
        [2] = SUPLA_ACTION_CAP_SHORT_PRESS_x2,
        [3] = SUPLA_ACTION_CAP_SHORT_PRESS_x3,
        [4] = SUPLA_ACTION_CAP_SHORT_PRESS_x4,
        [5] = SUPLA_ACTION_CAP_SHORT_PRESS_x5 //
    };

    data = supla_channel_get_data(ch);
    supla_channel_get_config(ch, &ch_config);
    press_time = data->init_time;

    if (is_active_level(data, data->pin_level) && data->init_time < DEAD_TIME_US) {
        // Dead time, ignore all
        data->init_time += EXP_POLL_INTERVAL_US;
        return;
    }

    data->pin_level = gpio_get_level(data->gpio);
    if (is_active_level(data, data->pin_level)) {
        // detection is active
        if (data->init_time == 0 && data->on_detect_cb) {
            //instant event
            data->on_detect_cb(data->gpio, INPUT_EVENT_INIT, data->cb_arg);
        }
        data->init_time += EXP_POLL_INTERVAL_US;
        data->idle_time = 0;
        if (!data->hold_sent && data->init_time >= data->hold_time_us) {
            data->hold_sent = 1;
            reset_click_buffer(data);
            data->on_detect_cb(data->gpio, INPUT_EVENT_HOLD, data->cb_arg);
            if (ch_config.action_trigger_caps & SUPLA_ACTION_CAP_HOLD)
                supla_channel_emit_action(ch, SUPLA_ACTION_CAP_HOLD);
        }
    } else {
        if (press_time > 0 && !data->hold_sent) {
            data->buf[data->ev_num % CLICK_EVENTS_MAX] = data->init_time / 1000;
            data->ev_num++;
        }
        if (press_time > 0 && data->hold_sent) {
            data->hold_sent = 0;
            data->idle_time = 0;
            reset_click_buffer(data);
            data->on_detect_cb(data->gpio, INPUT_EVENT_DONE, data->cb_arg);
        }
        data->idle_time += EXP_POLL_INTERVAL_US;
        data->init_time = 0;
    }
    if (data->idle_time > BUF_RESET_TIME_US && data->buf[0] != 0) {
        supla_log(LOG_DEBUG, "click buf[%d | %d | %d | %d | %d]", data->buf[0], data->buf[1],
                  data->buf[2], data->buf[3], data->buf[4]);

        valid_clicks = 0;
        for (int i = 0; i < CLICK_EVENTS_MAX; i++) {
            if (data->buf[i] >= data->click_min_time_ms && data->buf[i] <= data->click_max_time_ms)
                valid_clicks++;
        }
        if (valid_clicks) {
            data->on_detect_cb(data->gpio, valid_clicks, data->cb_arg);
            if (ch_config.action_trigger_caps & click_actions[valid_clicks])
                supla_channel_emit_action(ch, click_actions[valid_clicks]);
        }
        reset_click_buffer(data);
        data->on_detect_cb(data->gpio, INPUT_EVENT_DONE, data->cb_arg);
    }
}

supla_channel_t *supla_generic_input_create(const struct generic_input_config *input_conf)
{
    supla_channel_config_t at_channel_config = {
        .type = SUPLA_CHANNELTYPE_ACTIONTRIGGER,
        .supported_functions = SUPLA_CHANNELFNC_ACTIONTRIGGER,
        .default_function = SUPLA_CHANNELFNC_ACTIONTRIGGER,
        .action_trigger_caps = input_conf->action_trigger_caps,
        .action_trigger_related_channel = input_conf->related_channel
    };

    const int   active_level = (input_conf->active_level == ACTIVE_HIGH) ? 1 : 0;
    pull_mode_t pull_mode = input_conf->pull_mode;

    if (pull_mode == PULL_AUTO)
        pull_mode = active_level ? PULL_DOWN : PULL_UP;

    gpio_config_t gpio_conf = {
        .pin_bit_mask = (1ULL << input_conf->gpio),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = (pull_mode == PULL_UP) ? GPIO_PULLUP_ENABLE : GPIO_PULLUP_DISABLE,
        .pull_down_en = (pull_mode == PULL_DOWN) ? GPIO_PULLDOWN_ENABLE : GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE //
    };

    esp_timer_create_args_t timer_args = {
        .name = "input",
        .dispatch_method = ESP_TIMER_TASK,
        .callback = input_poll,
    };
    struct input_data *data;

    supla_channel_t *ch = supla_channel_create(&at_channel_config);
    if (!ch)
        return NULL;

    data = calloc(1, sizeof(struct input_data));
    if (!data) {
        supla_channel_free(ch);
        return NULL;
    }
    data->gpio = input_conf->gpio;
    data->active_level = active_level;
    data->pin_level = 1 - active_level;
    data->on_detect_cb = input_conf->on_event_cb;
    data->click_min_time_ms =
        resolve_input_time(input_conf->click_min_time_ms, CLICK_MIN_DEFAULT_MS);
    data->click_max_time_ms =
        resolve_input_time(input_conf->click_max_time_ms, CLICK_MAX_DEFAULT_MS);
    if (data->click_max_time_ms < data->click_min_time_ms)
        data->click_max_time_ms = data->click_min_time_ms;
    data->hold_time_us = resolve_input_time(input_conf->hold_time_ms, HOLD_DEFAULT_MS) * 1000U;
    data->cb_arg = input_conf->arg;
    supla_channel_set_data(ch, data);

    gpio_config(&gpio_conf);
    data->pin_level = gpio_get_level(data->gpio);
    timer_args.arg = ch;
    esp_timer_create(&timer_args, &data->timer);
    esp_timer_start_periodic(data->timer, EXP_POLL_INTERVAL_US);
    return ch;
}
