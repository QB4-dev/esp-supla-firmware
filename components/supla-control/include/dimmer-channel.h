/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef _SUPLA_DIMMER_CHANNEL_H_
#define _SUPLA_DIMMER_CHANNEL_H_

#include <libsupla/channel.h>
#include <rgbw.h>

/** Countdown dimmer. The logical light must outlive the channel. */
supla_channel_t *dimmer_channel_create(const rgbw_t *light);

/**
 * @brief Set current channel brightness.
 *
 * @param ch Target channel instance.
 * @param new_value Supla payload with brightness and optional duration.
 * @return SUPLA_RESULT_TRUE on success.
 */
int dimmer_set_brightness(supla_channel_t *ch, TSD_SuplaChannelNewValue *new_value);

/**
 * @brief Read current channel brightness.
 *
 * @param ch Target channel instance.
 * @param brightness Output pointer receiving brightness in percent (0-100).
 * @return ESP_OK on success, or ESP_ERR_INVALID_ARG when brightness is NULL.
 */
int dimmer_get_brightness(supla_channel_t *ch, uint8_t *brightness);

/**
 * @brief Set base brightness value used on fade-out.
 *
 * @param ch Target channel instance.
 * @param new_value Supla payload with brightness and optional duration.
 * @return SUPLA_RESULT_TRUE on success.
 */
int dimmer_set_base_brightness(supla_channel_t *ch, TSD_SuplaChannelNewValue *new_value);

/**
 * @brief Read configured base brightness value.
 *
 * @param ch Target channel instance.
 * @param brightness Output pointer receiving base brightness in percent (0-100).
 * @return ESP_OK on success, or ESP_ERR_INVALID_ARG when brightness is NULL.
 */
int dimmer_get_base_brightness(supla_channel_t *ch, uint8_t *brightness);

#endif /* _SUPLA_DIMMER_CHANNEL_H_ */
