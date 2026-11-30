/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef SUPLA_THERMOSTAT_HEAT_RELAY_H_
#define SUPLA_THERMOSTAT_HEAT_RELAY_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <esp_err.h>
#include <libsupla/channel.h>
#include <relay.h>

struct thermostat_heat_relay_config {
    relay_t *relay; /**< Initialized physical relay controlled by the aggregate. */
    supla_channel_t *const *thermostat_channels; /**< Thermostat channels to monitor. */
    size_t thermostat_count; /**< Number of channels in thermostat_channels. */
    uint32_t poll_interval_ms; /**< Poll interval; 0 selects the default interval. */
};

typedef struct thermostat_heat_relay thermostat_heat_relay_t;

/**
 * @brief Create an aggregate output controlled by the heating state of its
 *        thermostat channels.
 *
 * The relay is turned on while any monitored thermostat reports its heating
 * output active. Cooling and off states do not contribute to the output.
 * The thermostat channel pointers and relay are borrowed and must remain valid
 * until the aggregate is deleted.
 *
 * @param config Aggregate configuration.
 * @return Aggregate on success, or NULL if initialization fails.
 */
thermostat_heat_relay_t *thermostat_heat_relay_create(
    const struct thermostat_heat_relay_config *config);

/**
 * @brief Enable or disable polling of thermostat channels.
 *
 * Disabling stops polling and turns the physical relay off. Enabling
 * immediately recomputes demand before restarting polling.
 */
esp_err_t thermostat_heat_relay_set_enabled(thermostat_heat_relay_t *heat_relay,
                                            bool enabled);

/**
 * @brief Stop polling, turn off the physical relay, and release the aggregate.
 */
esp_err_t thermostat_heat_relay_delete(thermostat_heat_relay_t *heat_relay);

#endif /* SUPLA_THERMOSTAT_HEAT_RELAY_H_ */
