/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef SUPLA_HVAC_THERMOSTAT_CHANNEL_H_
#define SUPLA_HVAC_THERMOSTAT_CHANNEL_H_

#include <stdbool.h>
#include <stdint.h>
#include <libsupla/channel.h>
#include <hvac-controller.h>
#include <relay.h>

/**
 * @brief Configuration for a SUPLA HVAC thermostat with heating or cooling.
 *
 * @note The initial main thermometer channel is optional. When it is NULL,
 * the thermostat channel can still be registered, but its output remains off
 * until a valid HVAC configuration assigns a thermometer on the same device.
 * When provided, add the thermometer channel before this channel so its
 * channel number can be used in the HVAC configuration.
 * The main thermometer may be changed by cloud configuration to another
 * registered thermometer channel on the same device.
 * Add the auxiliary thermometer before this channel as well, when configured.
 * Register an optional HVAC source channel before this channel when assigning
 * one by default. The source assignment may be changed by cloud configuration.
 * The thermometer channels must be created with
 * supla_thermometer_channel_create(). The relay and channel objects are
 * borrowed and must remain valid until the thermostat channel is deleted.
 * Manual and weekly-schedule modes are persisted and restored from NVS.
 * Sensor errors apply the configured output-on-error state temporarily; normal
 * control resumes in the selected mode when valid readings return. The Cloud
 * subfunction selects heating or cooling operation; both use the same relay
 * and setpoint. Automatic HEAT_COOL operation is not supported.
 * Weekly schedules use the device's local time and timezone; configure the
 * device clock before enabling a schedule in the SUPLA app.
 */
struct thermostat_channel_config {
    supla_channel_t *thermometer_channel; /**< Optional initial main thermometer channel. */
    supla_channel_t *aux_thermometer_channel; /**< Optional generic auxiliary thermometer channel. */
    relay_t       *relay;                /**< Heating or cooling relay, borrowed by the channel. */
    unsigned char aux_thermometer_type; /**< SUPLA AuxThermometerType; required with the channel. */
    struct hvac_controller_options controller_options; /**< Controller options. */
    supla_channel_t *heat_or_cold_source_channel;      /**< Optional HVAC source channel. */
    float setpoint_c; /**< Initial setpoint in degrees Celsius; must be within the configured range. */
    uint32_t poll_interval_ms; /**< Poll interval in milliseconds; 0 selects 10 seconds. */
};

/**
 * @brief Create a SUPLA HVAC thermostat channel with selectable heat/cool subfunction.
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
int supla_thermostat_channel_delete(supla_channel_t *channel);

/**
 * @brief Set the thermostat's manual setpoint for its selected subfunction.
 *
 * This switches the thermostat to manual mode and disables its weekly schedule.
 *
 * @param channel Thermostat channel.
 * @param setpoint_c Setpoint in degrees Celsius; must be within the
 *                   configured setpoint range.
 * @return ESP_OK on success, or an ESP-IDF error code if the channel or value
 *         is invalid or the update fails.
 */
int supla_thermostat_channel_set_setpoint(supla_channel_t *channel, float setpoint_c);

/**
 * @brief Enable or disable manual thermostat operation.
 *
 * This switches the thermostat to manual mode and disables its weekly schedule.
 *
 * @param channel Thermostat channel.
 * @param enabled true to enable the selected subfunction, false to disable it.
 * @return ESP_OK on success, or an ESP-IDF error code if the channel is invalid
 *         or the update fails.
 */
int supla_thermostat_channel_set_enabled(supla_channel_t *channel, bool enabled);

#endif /* SUPLA_HVAC_THERMOSTAT_CHANNEL_H_ */
