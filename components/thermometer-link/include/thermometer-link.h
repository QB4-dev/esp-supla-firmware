/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef THERMOMETER_LINK_H_
#define THERMOMETER_LINK_H_

#include <stdint.h>
#include <thermometer.h>

struct thermometer_link_state;

/**
 * @brief Asynchronous HTTP-link backend for the generic thermometer API.
 *
 * HTTP requests run on a dedicated task. Thermometer reads return the most
 * recent successful primary or fallback sample. After the configured number
 * of consecutive primary request failures, a valid fallback sample is returned
 * with ESP_ERR_INVALID_RESPONSE to signal the primary failure. The URL and
 * optional fallback thermometer are borrowed until
 * thermometer_link_deinit().
 */
typedef struct thermometer_link {
    thermometer_t                  thermometer;
    const char                    *url;
    struct thermometer_link_state *state;
} thermometer_link_t;

/**
 * @brief Configuration for an HTTP-link thermometer.
 */
struct thermometer_link_config {
    const char    *url;                  /**< Endpoint URL, borrowed until deinitialization. */
    uint32_t       poll_interval_ms;     /**< Refresh interval; 0 selects 10 seconds. */
    thermometer_t *fallback_thermometer; /**< Optional initialized fallback, borrowed. */
    uint8_t        retries;              /**< Consecutive failures before fallback; 0 means 1. */
};

/**
 * @brief Initialize a thermometer that polls JSON from an HTTP link.
 *
 * The endpoint must return a JSON object with `connected: true` and a numeric
 * `temperature` property. After @c retries consecutive requests fail, the
 * optional fallback is read. A zero @c retries value uses the fallback on the
 * first failure. Successful fallback measurements remain usable while
 * returning ESP_ERR_INVALID_RESPONSE to signal the failed primary request. Any
 * successful primary request resets the consecutive failure count.
 *
 * @param link Caller-owned backend storage.
 * @param config Link configuration; must not be NULL.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t thermometer_link_init(thermometer_link_t                   *link,
                                const struct thermometer_link_config *config);

/**
 * @brief Stop polling and deinitialize an HTTP-link thermometer.
 *
 * @param link Initialized link thermometer.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t thermometer_link_deinit(thermometer_link_t *link);

#endif /* THERMOMETER_LINK_H_ */
