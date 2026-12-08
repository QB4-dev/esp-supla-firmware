#ifndef SUPLA_REMOTE_HVAC_SOURCE_CHANNEL_H_
#define SUPLA_REMOTE_HVAC_SOURCE_CHANNEL_H_

#include <stdbool.h>
#include <stdint.h>

#include <esp_err.h>
#include <libsupla/channel.h>
#include <libsupla/device.h>

struct remote_hvac_source_channel_config {
    uint32_t    poll_interval_ms;      /**< Thermostat polling interval; 0 selects 1 second. */
    uint32_t    enable_delay_seconds;  /**< Continuous heating demand before sending ON. */
    uint32_t    group_id;              /**< Must match the receiver's group ID. */
    const char *shared_secret;         /**< 16-64 byte HMAC key, copied during creation. */
    uint16_t    port;                  /**< UDP destination port; 0 selects the default. */
    uint32_t    heartbeat_interval_ms; /**< ON heartbeat; 0 selects 2 seconds. */
};

/**
 * @brief Register an HVAC source channel that broadcasts authenticated UDP requests.
 *
 * Attached thermostats control the source state. ON requests repeat as
 * heartbeats; OFF is sent immediately when all attached thermostats stop
 * heating. The matching receiver forces its relay OFF when these frames stop.
 */
supla_channel_t *
remote_hvac_source_channel_create(supla_dev_t                                    *device,
                                  const struct remote_hvac_source_channel_config *config);

bool remote_hvac_source_channel_is_valid(supla_channel_t *channel);

esp_err_t remote_hvac_source_channel_move_thermostat(supla_channel_t *old_source_channel,
                                                     supla_channel_t *new_source_channel,
                                                     supla_channel_t *thermostat_channel);

esp_err_t remote_hvac_source_channel_set_enabled(supla_channel_t *channel, bool enabled);

/**
 * @brief Stop sending, transmit OFF, and release sender state.
 *
 * The registered channel remains owned by the device.
 */
esp_err_t remote_hvac_source_channel_delete(supla_channel_t *channel);

#endif
