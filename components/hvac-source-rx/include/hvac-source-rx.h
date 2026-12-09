/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef HVAC_SOURCE_RX_H_
#define HVAC_SOURCE_RX_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <esp_err.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <relay.h>

/**
 * @brief Report a successfully applied remote state or fail-off transition.
 *
 * Accepted frames may report the current state again so clients can
 * resynchronize their published state. It runs synchronously; do not call
 * hvac_source_rx_set_enabled() or hvac_source_rx_deinit() from the callback.
 */
typedef void (*hvac_source_rx_state_changed_cb_t)(void *context, bool enabled);

typedef struct {
    uint32_t                          group_id;
    const uint8_t                    *key;
    size_t                            key_len;
    uint16_t                          port;                /* Zero selects port 45830. */
    uint32_t                          no_frame_timeout_ms; /* Zero selects 10000 ms. */
    relay_t *output; /* Borrowed, initialized relay. */
    /* Optional lock shared with relay users; borrowed for the receiver lifetime. */
    SemaphoreHandle_t                 output_mutex;
    hvac_source_rx_state_changed_cb_t on_state_changed;
    void                             *callback_context;
} hvac_source_rx_config_t;

typedef struct {
    void *private_state;
} hvac_source_rx_t;

/**
 * @brief Start listening and immediately force the borrowed output OFF.
 */
esp_err_t hvac_source_rx_init(hvac_source_rx_t *rx, const hvac_source_rx_config_t *config);

/**
 * @brief Enable or disable frame processing. Disabling forces the output OFF.
 */
esp_err_t hvac_source_rx_set_enabled(hvac_source_rx_t *rx, bool enabled);

/**
 * @brief Stop listening, force the output OFF, and release receiver resources.
 */
esp_err_t hvac_source_rx_deinit(hvac_source_rx_t *rx);

#endif /* HVAC_SOURCE_RX_H_ */
