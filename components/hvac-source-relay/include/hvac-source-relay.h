/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef HVAC_SOURCE_RELAY_H_
#define HVAC_SOURCE_RELAY_H_

#include <hvac-source.h>
#include <relay.h>

typedef struct hvac_source_relay {
    hvac_source_t source;
    void         *private_state;
} hvac_source_relay_t;

/**
 * @brief Adapt an initialized relay to the generic HVAC-source API.
 *
 * The relay is borrowed and must remain initialized until deinitialization.
 */
esp_err_t hvac_source_relay_init(hvac_source_relay_t *source_relay, relay_t *relay);

/**
 * @brief Disable the relay and release the adapter.
 */
esp_err_t hvac_source_relay_deinit(hvac_source_relay_t *source_relay);

#endif /* HVAC_SOURCE_RELAY_H_ */
