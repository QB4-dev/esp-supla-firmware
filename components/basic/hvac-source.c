/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/hvac-source.h"

#include <string.h>

esp_err_t hvac_source_init(hvac_source_t *source, const hvac_source_backend_t *backend,
                           void *context)
{
    if (!source || !backend || !backend->set_state)
        return ESP_ERR_INVALID_ARG;

    memset(source, 0, sizeof(*source));
    source->backend = backend;
    source->context = context;
    source->initialized = true;
    return ESP_OK;
}

esp_err_t hvac_source_set_state(hvac_source_t *source, bool enabled)
{
    if (!source || !source->initialized || !source->backend || !source->backend->set_state)
        return ESP_ERR_INVALID_ARG;

    return source->backend->set_state(source->context, enabled);
}

esp_err_t hvac_source_deinit(hvac_source_t *source)
{
    if (!source || !source->initialized || !source->backend || !source->backend->set_state)
        return ESP_ERR_INVALID_ARG;

    esp_err_t err = hvac_source_set_state(source, false);
    if (err != ESP_OK)
        return err;

    memset(source, 0, sizeof(*source));
    return ESP_OK;
}
