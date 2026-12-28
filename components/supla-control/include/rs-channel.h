/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#pragma once

#include <esp-supla.h>
#include <rollershutter.h>

#define RS_CH_SUPPORTED_FUNC_BITS                                                               \
    (SUPLA_BIT_FUNC_CONTROLLINGTHEROLLERSHUTTER | SUPLA_BIT_FUNC_CONTROLLINGTHEROOFWINDOW |     \
     SUPLA_BIT_FUNC_CONTROLLINGTHEFACADEBLIND | SUPLA_BIT_FUNC_TERRACE_AWNING |                 \
     SUPLA_BIT_FUNC_PROJECTOR_SCREEN | SUPLA_BIT_FUNC_CURTAIN | SUPLA_BIT_FUNC_VERTICAL_BLIND | \
     SUPLA_BIT_FUNC_ROLLER_GARAGE_DOOR)

/**
 * @brief Configuration for a timed or self-positioning roller shutter.
 *
 * The initialized shutter must remain valid until the channel is deleted.
 */
struct rs_channel_config {
    const rollershutter_t *shutter;
    unsigned int           supported_functions; /**< SUPLA_BIT_FUNC_* mask. */
    int                    default_function;    /**< SUPLA_CHANNELFNC_* value. */
};

/**
 * @brief Create a roller shutter channel.
 *
 * @param config Channel configuration; must not be NULL.
 * @return Created channel, or NULL on failure.
 */
supla_channel_t *supla_rs_channel_create(const struct rs_channel_config *config);

/**
 * @brief Stop the drive and detach its timer or position listener.
 *
 * The drive remains initialized and owned by the caller.
 *
 * @param ch Channel to delete.
 * @return ESP_OK on success, or an ESP-IDF/SUPLA error code.
 */
int supla_rs_channel_delete(supla_channel_t *ch);

int supla_rs_channel_move_stop(supla_channel_t *ch);
int supla_rs_channel_move_down(supla_channel_t *ch);
int supla_rs_channel_move_up(supla_channel_t *ch);
int supla_rs_channel_move_down_or_stop(supla_channel_t *ch);
int supla_rs_channel_move_up_or_stop(supla_channel_t *ch);
int supla_rs_channel_step_by_step(supla_channel_t *ch);
int supla_rs_channel_set_target_position(supla_channel_t *ch, int8_t target);
