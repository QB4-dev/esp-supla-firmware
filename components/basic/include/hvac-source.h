/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef HVAC_SOURCE_H_
#define HVAC_SOURCE_H_

#include <stdbool.h>

#include <esp_err.h>

/**
 * @brief Backend operations for an HVAC source.
 *
 * The backend and context must remain valid until hvac_source_deinit()
 * succeeds.
 */
typedef struct hvac_source_backend {
    esp_err_t (*set_state)(void *context, bool enabled);
} hvac_source_backend_t;

/**
 * @brief Caller-owned HVAC source instance.
 */
typedef struct hvac_source {
    const hvac_source_backend_t *backend;
    void                        *context;
    bool                         initialized;
} hvac_source_t;

/**
 * @brief Initialize a source with caller-provided backend operations.
 */
esp_err_t hvac_source_init(hvac_source_t *source, const hvac_source_backend_t *backend,
                           void *context);

/**
 * @brief Set whether the HVAC source is enabled.
 *
 * A true state represents an active heat/cool demand; each backend maps it to
 * its own actuator or transport.
 */
esp_err_t hvac_source_set_state(hvac_source_t *source, bool enabled);

/**
 * @brief Disable the source and release its backend association.
 */
esp_err_t hvac_source_deinit(hvac_source_t *source);

#endif /* HVAC_SOURCE_H_ */
