/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef SUPLA_HVAC_SOURCE_API_H_
#define SUPLA_HVAC_SOURCE_API_H_

#include <stdbool.h>

#include <esp_err.h>
#include <libsupla/channel.h>

/**
 * @brief Check whether a SUPLA channel implements the HVAC-source channel API.
 */
bool supla_hvac_source_is_valid(supla_channel_t *channel);

/**
 * @brief Move a thermostat between HVAC-source channels.
 *
 * Either source may be NULL. Source channels and the thermostat must belong
 * to the same device.
 */
esp_err_t supla_hvac_source_move_thermostat(supla_channel_t *old_source_channel,
                                            supla_channel_t *new_source_channel,
                                            supla_channel_t *thermostat_channel);

#endif /* SUPLA_HVAC_SOURCE_API_H_ */
