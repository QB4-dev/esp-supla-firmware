/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef SUPLA_THERMOSTAT_CHANNEL_H_
#define SUPLA_THERMOSTAT_CHANNEL_H_

#include <stdbool.h>
#include <stdint.h>
#include <libsupla/channel.h>
#include "hvac-controller.h"

/**
 * @brief Hardware callbacks used by the thermostat channel.
 */
struct thermostat_channel_hal {
    void *user_ctx; /**< Context passed to the callbacks below. */

    /**
     * @brief Read the main room temperature.
     *
     * @param ctx User context from user_ctx.
     * @param temperature_c Output pointer for the temperature in degrees Celsius.
     * @return 0 on success, or a non-zero error code on failure.
     */
    int (*read_temperature_c)(void *ctx, float *temperature_c);

    /**
     * @brief Read the auxiliary temperature.
     *
     * Required when auxiliary control or auxiliary temperature limits are enabled.
     *
     * @param ctx User context from user_ctx.
     * @param temperature_c Output pointer for the temperature in degrees Celsius.
     * @return 0 on success, or a non-zero error code on failure.
     */
    int (*read_aux_temperature_c)(void *ctx, float *temperature_c);

    /**
     * @brief Set the heating output state.
     *
     * @param ctx User context from user_ctx.
     * @param enabled true to enable heating, false to disable it.
     * @return 0 on success, or a non-zero error code on failure.
     */
    int (*set_heating)(void *ctx, bool enabled);
};

/**
 * @brief Configuration for a heating-only SUPLA HVAC channel.
 *
 * @note Add the main thermometer channel to the same SUPLA device before this
 * channel so its channel number can be used in the HVAC configuration.
 * Add the auxiliary thermometer before this channel as well, when configured.
 * Weekly schedules use the device's local time and timezone; configure the
 * device clock before enabling a schedule in the SUPLA app.
 */
struct thermostat_channel_config {
    struct thermostat_channel_hal hal; /**< Hardware callbacks and user context. */
    supla_channel_t *thermometer_channel; /**< Main room thermometer channel. */
    supla_channel_t *aux_thermometer_channel; /**< Optional auxiliary thermometer channel. */
    uint8_t aux_thermometer_type; /**< SUPLA auxiliary thermometer type; required with the channel. */
    struct hvac_controller_options controller_options; /**< Controller options; zero bounds select 0-40 C and zero hysteresis selects 0.5 C. */
    float setpoint_c; /**< Initial heating setpoint in degrees Celsius; must be within the configured range. */
    uint32_t poll_interval_ms; /**< Poll interval in milliseconds; 0 selects 10 seconds. */
    bool initially_enabled; /**< true to start heating enabled, false to start disabled. */
};

/**
 * @brief Create a heating-only SUPLA HVAC thermostat channel.
 *
 * @param config Channel configuration; must not be NULL.
 * @return Created channel on success, or NULL if configuration is invalid or
 *         channel resources cannot be allocated.
 */
supla_channel_t *supla_thermostat_channel_create(const struct thermostat_channel_config *config);

/**
 * @brief Delete a thermostat channel and release its resources.
 *
 * @param channel Thermostat channel to delete.
 * @return Result from supla_channel_free, or ESP_ERR_INVALID_ARG if channel is NULL.
 */
int              supla_thermostat_channel_delete(supla_channel_t *channel);

/**
 * @brief Set the thermostat's manual heating setpoint.
 *
 * This switches the thermostat to manual mode and disables its weekly schedule.
 *
 * @param channel Thermostat channel.
 * @param setpoint_c Heating setpoint in degrees Celsius; must be within the
 *                   configured setpoint range.
 * @return ESP_OK on success, or an ESP-IDF error code if the channel or value
 *         is invalid or the update fails.
 */
int              supla_thermostat_channel_set_setpoint(supla_channel_t *channel, float setpoint_c);

/**
 * @brief Enable or disable manual heating.
 *
 * This switches the thermostat to manual mode and disables its weekly schedule.
 *
 * @param channel Thermostat channel.
 * @param enabled true to enable heating, false to disable it.
 * @return ESP_OK on success, or an ESP-IDF error code if the channel is invalid
 *         or the update fails.
 */
int              supla_thermostat_channel_set_enabled(supla_channel_t *channel, bool enabled);

#endif /* SUPLA_THERMOSTAT_CHANNEL_H_ */
