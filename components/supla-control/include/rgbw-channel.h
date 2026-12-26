/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#pragma once

#include <stdbool.h>
#include <libsupla/channel.h>
#include <rgbw.h>

struct rgbw_channel_config {
    const rgbw_t *light; /**< Caller-owned, must outlive the channel. */
    unsigned int  supported_functions;
    int           default_function;
    const char   *caption;
    bool          software_fade; /**< Use 10 ms steps instead of native fading. */
    bool          rgbw_commands;
};

supla_channel_t *rgbw_channel_create(const struct rgbw_channel_config *config);
int              rgbw_channel_set_value(supla_channel_t *ch, TSD_SuplaChannelNewValue *new_value);
