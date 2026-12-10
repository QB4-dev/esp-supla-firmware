/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef SUPLA_HVAC_SOURCE_CHANNEL_H_
#define SUPLA_HVAC_SOURCE_CHANNEL_H_

#include <stdbool.h>
#include <stdint.h>

#include <esp_err.h>
#include <libsupla/channel.h>
#include <libsupla/device.h>
#include <relay.h>

struct hvac_source_channel_config {
    relay_t *relay;                /**< Initialized physical relay controlled by the source. */
    uint32_t poll_interval_ms;     /**< Poll interval; 0 selects the default interval. */
    uint32_t enable_delay_seconds; /**< Continuous heating-demand delay before relay-on. */
};

/**
 * @brief Create and register an HVAC source channel controlled by thermostat
 *        heating demand.
 *
 * Thermostats attach to this source after registration. The relay is turned on
 * after any attached thermostat continuously reports its heating output active
 * for the configured enable delay. Cooling and off states do not contribute;
 * loss of all heating demand turns the relay off immediately. The source starts
 * disabled; enable it after registering the thermostat channels.
 *
 * @param device SUPLA device to register the source channel with.
 * @param config Source configuration; its relay is borrowed.
 * @return Registered SUPLA source channel on success, or NULL if initialization fails.
 */
supla_channel_t *hvac_source_channel_create(supla_dev_t                             *device,
                                            const struct hvac_source_channel_config *config);

/**
 * @brief Check whether a SUPLA channel is a source channel created here.
 */
bool hvac_source_channel_is_valid(supla_channel_t *channel);

/**
 * @brief Move a thermostat from one source channel to another.
 *
 * Either source may be NULL. The thermostat and source channels must belong to
 * the same device. The association is updated atomically; enabled sources
 * recompute their relay state before this function returns.
 */
esp_err_t hvac_source_channel_move_thermostat(supla_channel_t *old_source_channel,
                                              supla_channel_t *new_source_channel,
                                              supla_channel_t *thermostat_channel);

/**
 * @brief Enable or disable polling of attached thermostat channels.
 *
 * Disabling stops polling and turns the physical relay off. Enabling
 * immediately recomputes demand before restarting polling.
 */
esp_err_t hvac_source_channel_set_active(supla_channel_t *source_channel, bool enabled);

/**
 * @brief Stop polling, turn off the physical relay, and release the source
 *        controller.
 *
 * The registered SUPLA channel is owned and released by the device.
 */
esp_err_t hvac_source_channel_delete(supla_channel_t *source_channel);

#endif /* SUPLA_HVAC_SOURCE_CHANNEL_H_ */
