/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef _SUPLA_CLICK_INPUT_H_
#define _SUPLA_CLICK_INPUT_H_

#include <esp-supla.h>
#include <input.h>

typedef enum {
    ACTIVE_LOW = 0, //
    ACTIVE_HIGH = 1
} active_level_t;

typedef enum {
    INPUT_EVENT_INIT = 0,
    INPUT_EVENT_CLICK1,
    INPUT_EVENT_CLICK2,
    INPUT_EVENT_CLICK3,
    INPUT_EVENT_CLICK4,
    INPUT_EVENT_CLICK5,
    INPUT_EVENT_HOLD,
    INPUT_EVENT_DONE
} input_event_t;

typedef void (*on_input_callback_t)(uint8_t id, input_event_t event, void *);

struct generic_input_config {
    const input_t      *input; /**< Caller-owned signal, must outlive the channel. */
    uint8_t             id;    /**< Board-defined callback identifier. */
    active_level_t      active_level;
    uint8_t             filter_samples; /**< Consecutive switch samples for an edge. */
    unsigned int        action_trigger_caps;
    supla_channel_t   **related_channel;
    on_input_callback_t on_event_cb;
    uint16_t            click_min_time_ms;
    uint16_t            click_max_time_ms;
    uint16_t            hold_time_ms;
    void               *arg;
};

supla_channel_t *supla_generic_input_create(const struct generic_input_config *input_conf);

/** Report debounced edges immediately, without waiting for multi-click detection. */
supla_channel_t *supla_switch_input_create(const struct generic_input_config *config);

#endif /* _SUPLA_CLICK_INPUT_H_ */
