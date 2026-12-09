/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef HVAC_SOURCE_TX_H_
#define HVAC_SOURCE_TX_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <esp_err.h>

typedef struct {
    uint32_t       group_id;
    const uint8_t *key;
    size_t         key_len;
    uint16_t       port;                  /* Zero selects port 45830. */
    uint32_t       heartbeat_interval_ms; /* Zero selects 2000 ms. */
} hvac_source_tx_config_t;

typedef struct {
    void *private_state;
} hvac_source_tx_t;

/**
 * @brief Initialize an authenticated UDP broadcast HVAC source.
 *
 * The key is copied during initialization. Use hvac_source_tx_set_enabled()
 * to control transmission.
 */
esp_err_t hvac_source_tx_init(hvac_source_tx_t *tx, const hvac_source_tx_config_t *config);

/**
 * @brief Start or stop transmitting the source state.
 */
esp_err_t hvac_source_tx_set_enabled(hvac_source_tx_t *tx, bool enabled);

/**
 * @brief Send OFF, stop heartbeats, and release the transmitter.
 */
esp_err_t hvac_source_tx_deinit(hvac_source_tx_t *tx);

#endif /* HVAC_SOURCE_TX_H_ */
