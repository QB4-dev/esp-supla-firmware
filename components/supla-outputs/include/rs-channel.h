/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef _SUPLA_RELAY_CHANNEL_H_
#define _SUPLA_RELAY_CHANNEL_H_

#include <esp-supla.h>
#include <relay.h>

#define RS_CH_SUPPORTED_FUNC_BITS                                                               \
    (SUPLA_BIT_FUNC_CONTROLLINGTHEROLLERSHUTTER | SUPLA_BIT_FUNC_CONTROLLINGTHEROOFWINDOW |     \
     SUPLA_BIT_FUNC_CONTROLLINGTHEFACADEBLIND | SUPLA_BIT_FUNC_TERRACE_AWNING |                 \
     SUPLA_BIT_FUNC_PROJECTOR_SCREEN | SUPLA_BIT_FUNC_CURTAIN | SUPLA_BIT_FUNC_VERTICAL_BLIND | \
     SUPLA_BIT_FUNC_ROLLER_GARAGE_DOOR)

/**
 * @brief Configuration for a relay-backed roller shutter channel.
 *
 * Both relays must be initialized, distinct instances and remain valid until
 * the channel is deleted.
 */
struct rs_channel_config {
    relay_t     *relay_open; /**< Initialized relay driving the open direction; borrowed. */
    relay_t     *relay_close; /**< Initialized relay driving the close direction; borrowed. */
    unsigned int supported_functions; /**< SUPLA_BIT_FUNC_* mask. */
    int          default_function; /**< SUPLA_CHANNELFNC_* value. */
};

/**
 * @brief Create a relay-backed roller shutter channel.
 *
 * @param config Channel configuration; must not be NULL.
 * @return Created channel, or NULL for invalid relays or allocation failure.
 */
supla_channel_t *supla_rs_channel_create(const struct rs_channel_config *config);

/**
 * @brief Delete the roller shutter channel and turn both relays off.
 *
 * The relay objects remain initialized and owned by the caller.
 *
 * @param ch Channel to delete.
 * @return ESP_OK on success, or an ESP-IDF/SUPLA error code.
 */
int              supla_rs_channel_delete(supla_channel_t *ch);

int supla_rs_channel_move_stop(supla_channel_t *ch);
int supla_rs_channel_move_down(supla_channel_t *ch);
int supla_rs_channel_move_up(supla_channel_t *ch);
int supla_rs_channel_move_down_or_stop(supla_channel_t *ch);
int supla_rs_channel_move_up_or_stop(supla_channel_t *ch);
int supla_rs_channel_step_by_step(supla_channel_t *ch);
int supla_rs_channel_set_target_position(supla_channel_t *ch, int8_t target);

#endif /* _SUPLA_RELAY_CHANNEL_H_ */
