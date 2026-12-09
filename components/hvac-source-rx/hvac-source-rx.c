/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "hvac-source-rx.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <hvac-source-protocol.h>
#include <lwip/inet.h>
#include <lwip/sockets.h>

#define RX_TASK_STACK_SIZE 4096
#define RX_TASK_PRIORITY (tskIDLE_PRIORITY + 1)
#define SELECT_TIMEOUT_MS 250
#define MICROSECONDS_PER_MILLISECOND 1000LL

static const char *TAG = "HVAC_SOURCE_RX";

struct hvac_source_rx_state {
    relay_t                          *output;
    SemaphoreHandle_t                 output_mutex;
    hvac_source_rx_state_changed_cb_t on_state_changed;
    void                             *callback_context;
    uint32_t                          group_id;
    uint32_t                          no_frame_timeout_ms;
    uint32_t                          last_sequence;
    uint16_t                          port;
    uint8_t                           key[HVAC_SOURCE_PROTOCOL_KEY_MAX_LEN];
    size_t                            key_len;
    int                               socket;
    TaskHandle_t                      task;
    SemaphoreHandle_t                 mutex;
    SemaphoreHandle_t                 task_stopped;
    int64_t                           last_frame_us;
    bool                              has_last_frame;
    bool                              sequence_valid;
    bool                              output_enabled;
    bool                              enabled;
    bool                              task_joined;
    volatile bool                     stopping;
};

static bool sequence_is_new(const struct hvac_source_rx_state *state, uint32_t sequence)
{
    uint32_t distance = sequence - state->last_sequence;
    return !state->sequence_valid || (distance != 0 && distance < UINT32_C(0x80000000));
}

static esp_err_t set_output_locked(struct hvac_source_rx_state *state, bool enabled)
{
    if (state->output_mutex &&
        xSemaphoreTake(state->output_mutex, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    esp_err_t err = relay_set_state(state->output, enabled);
    if (state->output_mutex && xSemaphoreGive(state->output_mutex) != pdTRUE && err == ESP_OK)
        err = ESP_FAIL;
    if (err == ESP_OK)
        state->output_enabled = enabled;
    return err;
}

static void notify_state_changed(struct hvac_source_rx_state *state, bool enabled)
{
    if (state->on_state_changed)
        state->on_state_changed(state->callback_context, enabled);
}

static void process_frame(struct hvac_source_rx_state *state, const uint8_t *frame,
                          size_t frame_len)
{
    uint32_t group_id;
    uint32_t sequence;
    bool     enabled;
    if (hvac_source_protocol_decode(frame, frame_len, state->key, state->key_len, &group_id,
                                    &enabled, &sequence) != ESP_OK ||
        group_id != state->group_id)
        return;

    if (xSemaphoreTake(state->mutex, portMAX_DELAY) != pdTRUE)
        return;
    if (!state->enabled || !sequence_is_new(state, sequence)) {
        xSemaphoreGive(state->mutex);
        return;
    }

    esp_err_t err = set_output_locked(state, enabled);
    if (err == ESP_OK) {
        state->last_sequence = sequence;
        state->sequence_valid = true;
        state->last_frame_us = esp_timer_get_time();
        state->has_last_frame = true;
        notify_state_changed(state, enabled);
    }
    xSemaphoreGive(state->mutex);

    if (err != ESP_OK)
        ESP_LOGE(TAG, "Failed to apply authenticated source state: %s", esp_err_to_name(err));
}

static void check_timeout(struct hvac_source_rx_state *state)
{
    if (xSemaphoreTake(state->mutex, portMAX_DELAY) != pdTRUE)
        return;

    int64_t timeout_us = (int64_t)state->no_frame_timeout_ms * MICROSECONDS_PER_MILLISECOND;
    bool    timed_out = state->enabled && state->has_last_frame &&
                     esp_timer_get_time() - state->last_frame_us >= timeout_us;
    esp_err_t err = ESP_OK;
    if (timed_out) {
        err = set_output_locked(state, false);
        if (err == ESP_OK) {
            state->has_last_frame = false;
            state->sequence_valid = false;
            ESP_LOGW(TAG, "No authenticated UDP frame before timeout; output forced OFF");
            notify_state_changed(state, false);
        }
    }
    xSemaphoreGive(state->mutex);

    if (timed_out && err != ESP_OK)
        ESP_LOGE(TAG, "Failed to force HVAC source OFF after timeout: %s", esp_err_to_name(err));
}

static void receiver_task(void *arg)
{
    struct hvac_source_rx_state *state = arg;
    uint8_t                      frame[256];

    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    while (!state->stopping) {
        fd_set read_fds;
        FD_ZERO(&read_fds);
        FD_SET(state->socket, &read_fds);
        struct timeval timeout = {
            .tv_sec = 0,
            .tv_usec = SELECT_TIMEOUT_MS * 1000,
        };
        int rc = select(state->socket + 1, &read_fds, NULL, NULL, &timeout);
        if (rc > 0 && FD_ISSET(state->socket, &read_fds)) {
            int received = recvfrom(state->socket, frame, sizeof(frame), 0, NULL, NULL);
            if (received >= 0)
                process_frame(state, frame, (size_t)received);
            else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
                ESP_LOGW(TAG, "UDP receive failed: errno=%d", errno);
        } else if (rc < 0 && errno != EINTR) {
            ESP_LOGW(TAG, "UDP select failed: errno=%d", errno);
            vTaskDelay(pdMS_TO_TICKS(SELECT_TIMEOUT_MS));
        }
        check_timeout(state);
    }

    xSemaphoreGive(state->task_stopped);
    vTaskDelete(NULL);
}

static void free_state(struct hvac_source_rx_state *state)
{
    if (!state)
        return;
    if (state->socket >= 0)
        close(state->socket);
    if (state->task_stopped)
        vSemaphoreDelete(state->task_stopped);
    if (state->mutex)
        vSemaphoreDelete(state->mutex);
    memset(state->key, 0, sizeof(state->key));
    free(state);
}

esp_err_t hvac_source_rx_init(hvac_source_rx_t *rx, const hvac_source_rx_config_t *config)
{
    if (!rx || !config || config->group_id == 0 || !config->key ||
        config->key_len < HVAC_SOURCE_PROTOCOL_KEY_MIN_LEN ||
        config->key_len > HVAC_SOURCE_PROTOCOL_KEY_MAX_LEN || !config->output ||
        !config->output->initialized || !config->output->backend ||
        !config->output->backend->set_state)
        return ESP_ERR_INVALID_ARG;

    memset(rx, 0, sizeof(*rx));
    struct hvac_source_rx_state *state = calloc(1, sizeof(*state));
    if (!state)
        return ESP_ERR_NO_MEM;
    state->socket = -1;
    state->output = config->output;
    state->output_mutex = config->output_mutex;
    state->on_state_changed = config->on_state_changed;
    state->callback_context = config->callback_context;
    state->group_id = config->group_id;
    state->no_frame_timeout_ms = config->no_frame_timeout_ms ? config->no_frame_timeout_ms : 10000;
    state->port = config->port ? config->port : HVAC_SOURCE_PROTOCOL_DEFAULT_PORT;
    state->key_len = config->key_len;
    memcpy(state->key, config->key, config->key_len);
    state->mutex = xSemaphoreCreateMutex();
    state->task_stopped = xSemaphoreCreateBinary();
    if (!state->mutex || !state->task_stopped) {
        free_state(state);
        return ESP_ERR_NO_MEM;
    }

    state->socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (state->socket < 0) {
        ESP_LOGE(TAG, "Failed to create UDP listener: errno=%d", errno);
        free_state(state);
        return ESP_FAIL;
    }

    int reuse_address = 1;
    if (setsockopt(state->socket, SOL_SOCKET, SO_REUSEADDR, &reuse_address,
                   sizeof(reuse_address)) != 0) {
        ESP_LOGE(TAG, "Failed to configure UDP listener: errno=%d", errno);
        free_state(state);
        return ESP_FAIL;
    }
    struct sockaddr_in local_address = {
        .sin_family = AF_INET,
        .sin_port = htons(state->port),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(state->socket, (struct sockaddr *)&local_address, sizeof(local_address)) != 0) {
        ESP_LOGE(TAG, "Failed to bind UDP port %u: errno=%d", state->port, errno);
        free_state(state);
        return ESP_FAIL;
    }

    esp_err_t err = relay_set_state(state->output, false);
    if (err != ESP_OK) {
        free_state(state);
        return err;
    }

    state->output_enabled = false;
    state->enabled = true;
    state->has_last_frame = true;
    state->last_frame_us = esp_timer_get_time();
    if (xTaskCreate(receiver_task, "hvac-source-rx", RX_TASK_STACK_SIZE, state, RX_TASK_PRIORITY,
                    &state->task) != pdPASS) {
        free_state(state);
        return ESP_ERR_NO_MEM;
    }
    rx->private_state = state;
    xTaskNotifyGive(state->task);
    return ESP_OK;
}

esp_err_t hvac_source_rx_set_enabled(hvac_source_rx_t *rx, bool enabled)
{
    struct hvac_source_rx_state *state = rx ? rx->private_state : NULL;
    if (!state)
        return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(state->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;

    if (state->enabled == enabled && (enabled || !state->output_enabled)) {
        xSemaphoreGive(state->mutex);
        return ESP_OK;
    }

    esp_err_t err = ESP_OK;
    if (state->enabled != enabled) {
        state->enabled = enabled;
        state->sequence_valid = false;
        state->has_last_frame = enabled;
        if (enabled)
            state->last_frame_us = esp_timer_get_time();
    }
    if (!enabled)
        err = set_output_locked(state, false);
    if (err == ESP_OK && !enabled)
        notify_state_changed(state, false);
    xSemaphoreGive(state->mutex);
    return err;
}

esp_err_t hvac_source_rx_deinit(hvac_source_rx_t *rx)
{
    struct hvac_source_rx_state *state = rx ? rx->private_state : NULL;
    if (!state)
        return ESP_ERR_INVALID_ARG;

    if (!state->task_joined) {
        hvac_source_rx_set_enabled(rx, false);
        state->stopping = true;
        xTaskNotifyGive(state->task);
        if (xSemaphoreTake(state->task_stopped, portMAX_DELAY) != pdTRUE)
            return ESP_FAIL;
        state->task_joined = true;
    }

    if (xSemaphoreTake(state->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    esp_err_t err = set_output_locked(state, false);
    if (err == ESP_OK)
        notify_state_changed(state, false);
    xSemaphoreGive(state->mutex);
    if (err != ESP_OK)
        return err;
    free_state(state);
    memset(rx, 0, sizeof(*rx));
    return ESP_OK;
}
