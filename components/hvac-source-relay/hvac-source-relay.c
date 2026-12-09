/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/hvac-source-relay.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <stdlib.h>
#include <string.h>

struct hvac_source_relay_state {
    relay_t          *relay;
    SemaphoreHandle_t mutex;
};

static esp_err_t hvac_source_relay_set_state(void *context, bool enabled)
{
    struct hvac_source_relay_state *state = context;
    if (!state)
        return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(state->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;

    esp_err_t err = relay_set_state(state->relay, enabled);
    if (xSemaphoreGive(state->mutex) != pdTRUE && err == ESP_OK)
        err = ESP_FAIL;
    return err;
}

static const hvac_source_backend_t hvac_source_relay_backend = {
    .set_state = hvac_source_relay_set_state,
};

esp_err_t hvac_source_relay_init(hvac_source_relay_t *source_relay, relay_t *relay)
{
    if (!source_relay || !relay || !relay->initialized || !relay->backend ||
        !relay->backend->set_state || !relay->backend->get_state)
        return ESP_ERR_INVALID_ARG;

    memset(source_relay, 0, sizeof(*source_relay));
    struct hvac_source_relay_state *state = calloc(1, sizeof(*state));
    if (!state)
        return ESP_ERR_NO_MEM;
    state->mutex = xSemaphoreCreateMutex();
    if (!state->mutex) {
        free(state);
        return ESP_ERR_NO_MEM;
    }
    state->relay = relay;

    esp_err_t err = hvac_source_init(&source_relay->source, &hvac_source_relay_backend, state);
    if (err != ESP_OK) {
        vSemaphoreDelete(state->mutex);
        free(state);
        memset(source_relay, 0, sizeof(*source_relay));
        return err;
    }
    source_relay->private_state = state;
    return err;
}

esp_err_t hvac_source_relay_deinit(hvac_source_relay_t *source_relay)
{
    if (!source_relay)
        return ESP_ERR_INVALID_ARG;

    esp_err_t err = hvac_source_deinit(&source_relay->source);
    if (err != ESP_OK)
        return err;

    struct hvac_source_relay_state *state = source_relay->private_state;
    if (!state)
        return ESP_ERR_INVALID_STATE;
    vSemaphoreDelete(state->mutex);
    free(state);
    memset(source_relay, 0, sizeof(*source_relay));
    return ESP_OK;
}
