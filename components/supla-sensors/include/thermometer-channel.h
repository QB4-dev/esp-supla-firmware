/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef SUPLA_THERMOMETER_CHANNEL_H_
#define SUPLA_THERMOMETER_CHANNEL_H_

#include <stdbool.h>
#include <stdint.h>
#include <libsupla/channel.h>
#include <thermometer.h>

/**
 * @brief Configuration for a SUPLA channel backed by a thermometer.
 */
struct thermometer_channel_config {
    thermometer_t *thermometer; /**< Initialized thermometer borrowed by this channel. */
    const char *default_caption; /**< Optional caption; NULL leaves it to the server. */
    uint32_t poll_interval_ms; /**< Poll interval; 0 selects the default. */
    bool include_humidity; /**< Publish as a temperature/humidity channel. */
};

/**
 * @brief Create a SUPLA thermometer channel using the generic thermometer API.
 *
 * The channel borrows the thermometer; its storage must remain valid until the
 * channel has been deleted.
 *
 * @param config Channel configuration; must not be NULL.
 * @return Created channel on success, or NULL if configuration or allocation
 *         fails.
 */
supla_channel_t *supla_thermometer_channel_create(
    const struct thermometer_channel_config *config);

/**
 * @brief Read the most recently polled measurements.
 *
 * Either output may be NULL. At least one output must be provided. Requesting
 * humidity from a temperature-only channel returns ESP_ERR_NOT_SUPPORTED.
 * A fallback sample is copied to the outputs and returns
 * ESP_ERR_INVALID_RESPONSE to signal that the primary sensor failed.
 *
 * @param channel Thermometer channel.
 * @param temperature_c Optional temperature output in degrees Celsius.
 * @param humidity_percent Optional relative-humidity output in percent.
 * @return ESP_OK on a normal sample, ESP_ERR_INVALID_RESPONSE with a valid
 *         fallback sample when the primary sensor failed, ESP_ERR_INVALID_STATE
 *         before the first sample, or another ESP error on failure.
 */
esp_err_t supla_thermometer_channel_get_local(supla_channel_t *channel,
                                               float *temperature_c,
                                               float *humidity_percent);

/**
 * @brief Stop polling and release a SUPLA thermometer channel.
 *
 * @param channel Channel to delete.
 * @return Result from supla_channel_free, or an ESP error on failure.
 */
int supla_thermometer_channel_delete(supla_channel_t *channel);

#endif /* SUPLA_THERMOMETER_CHANNEL_H_ */
