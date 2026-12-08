/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "hvac-source-tx.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <sdkconfig.h>
#include <esp_log.h>
#ifdef CONFIG_IDF_TARGET_ESP8266
#include <esp_system.h>
#else
#include <esp_random.h>
#endif
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <hvac-source-protocol.h>
#include <lwip/inet.h>
#include <lwip/sockets.h>

#define DEFAULT_HEARTBEAT_INTERVAL_MS 2000

static const char *TAG = "HVAC_SOURCE_TX";

struct hvac_source_tx_state {
    uint32_t           group_id;
    uint32_t           sequence;
    uint32_t           heartbeat_interval_ms;
    uint16_t           port;
    uint8_t            key[HVAC_SOURCE_PROTOCOL_KEY_MAX_LEN];
    size_t             key_len;
    int                socket;
    esp_timer_handle_t timer;
    SemaphoreHandle_t  mutex;
    bool               enabled;
};

static esp_err_t send_state_locked(struct hvac_source_tx_state *state, bool enabled)
{
    uint8_t            frame[HVAC_SOURCE_PROTOCOL_FRAME_SIZE];
    struct sockaddr_in destination = {
        .sin_family = AF_INET,
        .sin_port = htons(state->port),
        .sin_addr.s_addr = htonl(INADDR_BROADCAST),
    };

    esp_err_t err = hvac_source_protocol_encode(state->group_id, enabled, state->sequence++,
                                                state->key, state->key_len, frame);
    if (err != ESP_OK)
        return err;

    int sent = sendto(state->socket, frame, sizeof(frame), 0, (struct sockaddr *)&destination,
                      sizeof(destination));
    if (sent != (int)sizeof(frame)) {
        ESP_LOGW(TAG, "UDP broadcast failed: errno=%d", errno);
        return ESP_FAIL;
    }
    return ESP_OK;
}

static void heartbeat_callback(void *arg)
{
    struct hvac_source_tx_state *state = arg;
    if (xSemaphoreTake(state->mutex, 0) != pdTRUE)
        return;
    if (state->enabled) {
        esp_err_t err = send_state_locked(state, true);
        if (err != ESP_OK)
            ESP_LOGW(TAG, "ON heartbeat failed: %s", esp_err_to_name(err));
    }
    xSemaphoreGive(state->mutex);
}

static esp_err_t tx_set_state(void *context, bool enabled)
{
    struct hvac_source_tx_state *state = context;
    if (!state)
        return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(state->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;

    esp_err_t err = ESP_OK;
    if (state->enabled == enabled) {
        xSemaphoreGive(state->mutex);
        return ESP_OK;
    }

    if (enabled) {
        err = send_state_locked(state, true);
        if (err == ESP_OK && !state->enabled) {
            err = esp_timer_start_periodic(state->timer,
                                           (uint64_t)state->heartbeat_interval_ms * 1000);
            if (err != ESP_OK) {
                esp_err_t off_err = send_state_locked(state, false);
                if (off_err != ESP_OK)
                    ESP_LOGE(TAG, "Failed to send OFF after heartbeat start error: %s",
                             esp_err_to_name(off_err));
            } else {
                state->enabled = true;
            }
        }
    } else {
        state->enabled = false;
        esp_err_t timer_err = esp_timer_stop(state->timer);
        if (timer_err == ESP_ERR_INVALID_STATE)
            timer_err = ESP_OK;
        err = send_state_locked(state, false);
        if (err == ESP_OK)
            err = timer_err;
    }

    xSemaphoreGive(state->mutex);
    return err;
}

static const hvac_source_backend_t tx_backend = {
    .set_state = tx_set_state,
};

esp_err_t hvac_source_tx_init(hvac_source_tx_t *tx, const hvac_source_tx_config_t *config)
{
    if (!tx || !config || config->group_id == 0 || !config->key ||
        config->key_len < HVAC_SOURCE_PROTOCOL_KEY_MIN_LEN ||
        config->key_len > HVAC_SOURCE_PROTOCOL_KEY_MAX_LEN)
        return ESP_ERR_INVALID_ARG;

    memset(tx, 0, sizeof(*tx));
    struct hvac_source_tx_state *state = calloc(1, sizeof(*state));
    if (!state)
        return ESP_ERR_NO_MEM;
    state->socket = -1;
    state->group_id = config->group_id;
    state->sequence = esp_random();
    state->heartbeat_interval_ms = config->heartbeat_interval_ms ? config->heartbeat_interval_ms :
                                                                   DEFAULT_HEARTBEAT_INTERVAL_MS;
    state->port = config->port ? config->port : HVAC_SOURCE_PROTOCOL_DEFAULT_PORT;
    state->key_len = config->key_len;
    memcpy(state->key, config->key, config->key_len);

    state->mutex = xSemaphoreCreateMutex();
    if (!state->mutex) {
        memset(state->key, 0, sizeof(state->key));
        free(state);
        return ESP_ERR_NO_MEM;
    }

    state->socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (state->socket < 0) {
        ESP_LOGE(TAG, "Failed to create UDP sender socket: errno=%d", errno);
        vSemaphoreDelete(state->mutex);
        memset(state->key, 0, sizeof(state->key));
        free(state);
        return ESP_FAIL;
    }

    int broadcast_enabled = 1;
    if (setsockopt(state->socket, SOL_SOCKET, SO_BROADCAST, &broadcast_enabled,
                   sizeof(broadcast_enabled)) != 0) {
        ESP_LOGE(TAG, "Failed to enable UDP broadcast: errno=%d", errno);
        close(state->socket);
        vSemaphoreDelete(state->mutex);
        memset(state->key, 0, sizeof(state->key));
        free(state);
        return ESP_FAIL;
    }

    esp_timer_create_args_t timer_args = {
        .callback = heartbeat_callback,
        .arg = state,
        .name = "hvac_source_tx",
    };
    esp_err_t err = esp_timer_create(&timer_args, &state->timer);
    if (err != ESP_OK) {
        close(state->socket);
        vSemaphoreDelete(state->mutex);
        memset(state->key, 0, sizeof(state->key));
        free(state);
        return err;
    }

    err = hvac_source_init(&tx->source, &tx_backend, state);
    if (err != ESP_OK) {
        esp_timer_delete(state->timer);
        close(state->socket);
        vSemaphoreDelete(state->mutex);
        memset(state->key, 0, sizeof(state->key));
        free(state);
        return err;
    }
    tx->private_state = state;
    return ESP_OK;
}

esp_err_t hvac_source_tx_deinit(hvac_source_tx_t *tx)
{
    if (!tx || !tx->private_state)
        return ESP_ERR_INVALID_ARG;

    struct hvac_source_tx_state *state = tx->private_state;
    esp_err_t off_err = tx->source.initialized ? hvac_source_set_state(&tx->source, false) : ESP_OK;
    esp_err_t err = esp_timer_delete(state->timer);
    if (err != ESP_OK)
        return err;
    int close_result = close(state->socket);
    memset(state->key, 0, sizeof(state->key));
    vSemaphoreDelete(state->mutex);
    free(state);
    memset(tx, 0, sizeof(*tx));
    return off_err != ESP_OK ? off_err : (close_result == 0 ? ESP_OK : ESP_FAIL);
}
