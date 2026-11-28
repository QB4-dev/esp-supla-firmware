/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef THERMOMETER_LINK_H_
#define THERMOMETER_LINK_H_

#include <thermometer.h>

/**
 * @brief HTTP-link backend for the generic thermometer API.
 *
 * The URL is borrowed and must remain valid until thermometer_link_deinit().
 */
typedef struct thermometer_link {
    thermometer_t thermometer;
    const char *url;
} thermometer_link_t;

/**
 * @brief Initialize a thermometer that reads JSON from an HTTP link.
 *
 * The endpoint must return a JSON object with `connected: true` and a numeric
 * `temperature` property.
 *
 * @param link Caller-owned backend storage.
 * @param url Non-empty endpoint URL; borrowed until deinitialization.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t thermometer_link_init(thermometer_link_t *link, const char *url);

/**
 * @brief Deinitialize an HTTP-link thermometer.
 *
 * @param link Initialized link thermometer.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t thermometer_link_deinit(thermometer_link_t *link);

#endif /* THERMOMETER_LINK_H_ */
