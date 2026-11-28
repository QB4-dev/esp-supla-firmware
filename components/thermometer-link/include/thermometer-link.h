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
 * recent successful sample and report ESP_ERR_INVALID_STATE until the first
 * successful request. The URL is borrowed and must remain valid until
 * thermometer_link_deinit().
 */
typedef struct thermometer_link {
    thermometer_t thermometer;
    const char *url;
    struct thermometer_link_state *state;
} thermometer_link_t;

/**
 * @brief Configuration for an HTTP-link thermometer.
 */
struct thermometer_link_config {
    const char *url; /**< Endpoint URL, borrowed until deinitialization. */
    uint32_t poll_interval_ms; /**< Refresh interval; 0 selects 10 seconds. */
};

/**
 * @brief Initialize a thermometer that polls JSON from an HTTP link.
 *
 * The endpoint must return a JSON object with `connected: true` and a numeric
 * `temperature` property.
 *
 * @param link Caller-owned backend storage.
 * @param config Link configuration; must not be NULL.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t thermometer_link_init(thermometer_link_t *link,
                                const struct thermometer_link_config *config);

/**
 * @brief Stop polling and deinitialize an HTTP-link thermometer.
 *
 * @param link Initialized link thermometer.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t thermometer_link_deinit(thermometer_link_t *link);

#endif /* THERMOMETER_LINK_H_ */
