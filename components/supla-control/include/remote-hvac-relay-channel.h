#ifndef SUPLA_REMOTE_HVAC_RELAY_CHANNEL_H_
#define SUPLA_REMOTE_HVAC_RELAY_CHANNEL_H_

#include <stdbool.h>
#include <stdint.h>

#include <esp_err.h>
#include <libsupla/channel.h>
#include <libsupla/device.h>
#include <relay.h>

/** Called synchronously after a successfully applied remote relay state change. */
typedef void (*remote_hvac_relay_state_changed_cb_t)(void *context, bool is_on);

struct remote_hvac_relay_channel_config {
    relay_t    *relay;         /**< Initialized relay controlled by authenticated UDP requests. */
    uint32_t    group_id;      /**< Must match the sender's group ID. */
    const char *shared_secret; /**< 16-64 byte HMAC key, copied during creation. */
    uint16_t    port;          /**< UDP listener port; 0 selects the default. */
    uint32_t fail_off_timeout_seconds; /**< No valid frame before this timeout turns relay off. */
    remote_hvac_relay_state_changed_cb_t on_state_changed; /**< Optional successful state-change callback. */
    void *callback_context; /**< Context passed to on_state_changed. */
};

/**
 * @brief Register a relay channel controlled by a matching authenticated HVAC sender.
 *
 * A valid OFF frame disables the relay immediately. A valid ON frame enables
 * it; if valid frames stop arriving, the relay is forced OFF after the timeout.
 */
supla_channel_t *
remote_hvac_relay_channel_create(supla_dev_t                                   *device,
                                 const struct remote_hvac_relay_channel_config *config);

/**
 * @brief Enable or disable UDP relay control; disabling forces the output OFF.
 */
esp_err_t remote_hvac_relay_channel_set_enabled(supla_channel_t *channel, bool enabled);

/**
 * @brief Stop listening, force the relay OFF, and release receiver state.
 *
 * The registered channel remains owned by the device.
 */
esp_err_t remote_hvac_relay_channel_delete(supla_channel_t *channel);

#endif
