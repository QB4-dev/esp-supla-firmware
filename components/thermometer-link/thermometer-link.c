/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/thermometer-link.h"
#include <cJSON.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(CONFIG_MBEDTLS_CERTIFICATE_BUNDLE)
#include <esp_crt_bundle.h>
#endif

#define HTTP_TIMEOUT_MS 10000
#define MAX_RESPONSE_SIZE 1024
#define DEFAULT_POLL_INTERVAL_MS 10000
#define POLL_TASK_STACK_SIZE 8192

static const char *TAG = "thermometer-link";

struct thermometer_link_state {
    TickType_t        poll_interval;
    TaskHandle_t      poll_task;
    SemaphoreHandle_t sample_mutex;
    SemaphoreHandle_t task_stopped;
    thermometer_t    *fallback_thermometer;
    uint8_t           retries;
    uint8_t           consecutive_failures;
    bool              has_sample;
    float             temperature_c;
    esp_err_t         read_error;
};

struct http_response {
    char   body[MAX_RESPONSE_SIZE + 1];
    size_t size;
    bool   too_large;
};

static esp_err_t response_event_handler(esp_http_client_event_t *event)
{
    if (event->event_id != HTTP_EVENT_ON_DATA || event->data_len <= 0)
        return ESP_OK;

    struct http_response *response = event->user_data;
    if (!response)
        return ESP_ERR_INVALID_ARG;

    size_t data_size = (size_t)event->data_len;
    if (data_size > MAX_RESPONSE_SIZE - response->size) {
        response->too_large = true;
        return ESP_OK;
    }

    memcpy(response->body + response->size, event->data, data_size);
    response->size += data_size;
    response->body[response->size] = '\0';
    return ESP_OK;
}

static esp_err_t parse_temperature(const char *json, float *temperature_c)
{
    cJSON *root = cJSON_Parse(json);
    if (!root)
        return ESP_ERR_INVALID_RESPONSE;

    cJSON    *connected = cJSON_GetObjectItem(root, "connected");
    cJSON    *temperature = cJSON_GetObjectItem(root, "temperature");
    esp_err_t err = ESP_OK;
    if (!connected || connected->type != cJSON_True) {
        err = ESP_ERR_INVALID_STATE;
    } else if (!temperature || temperature->type != cJSON_Number ||
               !isfinite(temperature->valuedouble) || !isfinite((float)temperature->valuedouble)) {
        err = ESP_ERR_INVALID_RESPONSE;
    } else {
        *temperature_c = (float)temperature->valuedouble;
    }

    cJSON_Delete(root);
    return err;
}

static esp_err_t fetch_temperature(const char *url, float *temperature_c)
{
    struct http_response     response = { 0 };
    esp_http_client_config_t config = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .event_handler = response_event_handler,
        .user_data = &response,
#if defined(CONFIG_MBEDTLS_CERTIFICATE_BUNDLE)
        .crt_bundle_attach = esp_crt_bundle_attach,
#endif
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client)
        return ESP_ERR_NO_MEM;

    esp_err_t err = esp_http_client_set_header(client, "Accept", "application/json");
    if (err == ESP_OK)
        err = esp_http_client_perform(client);
    if (err == ESP_OK) {
        int status_code = esp_http_client_get_status_code(client);
        if (status_code < 200 || status_code >= 300) {
            ESP_LOGW(TAG, "Thermometer returned HTTP status %d", status_code);
            err = ESP_FAIL;
        } else if (response.too_large) {
            err = ESP_ERR_INVALID_SIZE;
        } else {
            err = parse_temperature(response.body, temperature_c);
        }
    }

    esp_err_t cleanup_err = esp_http_client_cleanup(client);
    if (err == ESP_OK && cleanup_err != ESP_OK)
        err = cleanup_err;
    return err;
}

static void thermometer_link_poll_task(void *arg)
{
    thermometer_link_t            *link = arg;
    struct thermometer_link_state *state = link->state;

    for (;;) {
        float     temperature_c;
        esp_err_t request_error = fetch_temperature(link->url, &temperature_c);
        esp_err_t read_error = request_error;
        bool      has_sample = request_error == ESP_OK;
        bool      use_fallback = false;
        uint8_t   retry_limit = state->retries ? state->retries : 1;

        if (request_error == ESP_OK) {
            state->consecutive_failures = 0;
        } else {
            if (state->consecutive_failures < UINT8_MAX)
                state->consecutive_failures++;
            use_fallback = state->fallback_thermometer &&
                           state->consecutive_failures >= retry_limit;
        }

        if (use_fallback) {
            esp_err_t fallback_error =
                thermometer_read(state->fallback_thermometer, &temperature_c);
            if (fallback_error == ESP_OK) {
                has_sample = true;
                read_error = ESP_ERR_INVALID_STATE;
                ESP_LOGW(
                    TAG,
                    "Link thermometer request %u/%u failed (%s); using fallback temperature %.2f C",
                    (unsigned)state->consecutive_failures, (unsigned)retry_limit,
                    esp_err_to_name(request_error), (double)temperature_c);
            } else {
                read_error = fallback_error;
                ESP_LOGW(TAG,
                         "Link thermometer request %u/%u failed (%s); fallback read failed (%s)",
                         (unsigned)state->consecutive_failures, (unsigned)retry_limit,
                         esp_err_to_name(request_error), esp_err_to_name(read_error));
            }
        } else if (request_error != ESP_OK) {
            ESP_LOGW(TAG, "Link thermometer request %u/%u failed: %s",
                     (unsigned)state->consecutive_failures, (unsigned)retry_limit,
                     esp_err_to_name(request_error));
        }

        if (xSemaphoreTake(state->sample_mutex, portMAX_DELAY) != pdTRUE) {
            ESP_LOGE(TAG, "Failed to lock link thermometer sample");
        } else {
            state->has_sample = has_sample;
            if (state->has_sample)
                state->temperature_c = temperature_c;
            state->read_error = read_error;
            if (xSemaphoreGive(state->sample_mutex) != pdTRUE)
                ESP_LOGE(TAG, "Failed to unlock link thermometer sample");
        }

        if (ulTaskNotifyTake(pdTRUE, state->poll_interval) != 0)
            break;
    }

    if (xSemaphoreGive(state->task_stopped) != pdTRUE)
        ESP_LOGE(TAG, "Failed to signal link thermometer task exit");
    vTaskSuspend(NULL);
}

static esp_err_t thermometer_link_read_measurements(void *context, float *temperature_c,
                                                    float *humidity_percent)
{
    thermometer_link_t            *link = context;
    struct thermometer_link_state *state;

    if (!link)
        return ESP_ERR_INVALID_ARG;
    if (humidity_percent)
        return ESP_ERR_NOT_SUPPORTED;
    if (!temperature_c)
        return ESP_ERR_INVALID_ARG;

    state = link->state;
    if (!state || xSemaphoreTake(state->sample_mutex, portMAX_DELAY) != pdTRUE)
        return ESP_FAIL;

    esp_err_t err = state->read_error;
    if (state->has_sample)
        *temperature_c = state->temperature_c;
    if (xSemaphoreGive(state->sample_mutex) != pdTRUE)
        err = ESP_FAIL;
    return err;
}

static const thermometer_backend_t thermometer_link_backend = {
    .read_measurements = thermometer_link_read_measurements,
};

esp_err_t thermometer_link_init(thermometer_link_t                   *link,
                                const struct thermometer_link_config *config)
{
    if (!link || !config || !config->url || !config->url[0])
        return ESP_ERR_INVALID_ARG;

    memset(link, 0, sizeof(*link));
    struct thermometer_link_state *state = calloc(1, sizeof(*state));
    if (!state)
        return ESP_ERR_NO_MEM;

    state->sample_mutex = xSemaphoreCreateMutex();
    state->task_stopped = xSemaphoreCreateBinary();
    state->read_error = ESP_ERR_INVALID_STATE;
    if (!state->sample_mutex || !state->task_stopped) {
        if (state->task_stopped)
            vSemaphoreDelete(state->task_stopped);
        if (state->sample_mutex)
            vSemaphoreDelete(state->sample_mutex);
        free(state);
        return ESP_ERR_NO_MEM;
    }

    uint32_t interval_ms = config->poll_interval_ms ? config->poll_interval_ms :
                                                      DEFAULT_POLL_INTERVAL_MS;
    state->poll_interval = pdMS_TO_TICKS(interval_ms);
    if (state->poll_interval == 0)
        state->poll_interval = 1;
    state->retries = config->retries;
    if (config->fallback_thermometer &&
        (!config->fallback_thermometer->initialized || !config->fallback_thermometer->backend ||
         !config->fallback_thermometer->backend->read_measurements ||
         config->fallback_thermometer == &link->thermometer)) {
        vSemaphoreDelete(state->task_stopped);
        vSemaphoreDelete(state->sample_mutex);
        free(state);
        return ESP_ERR_INVALID_ARG;
    }
    state->fallback_thermometer = config->fallback_thermometer;
    link->url = config->url;
    link->state = state;

    esp_err_t err = thermometer_init(&link->thermometer, &thermometer_link_backend, link);
    if (err == ESP_OK &&
        xTaskCreate(thermometer_link_poll_task, "thermometer-link", POLL_TASK_STACK_SIZE, link,
                    tskIDLE_PRIORITY + 1, &state->poll_task) != pdPASS)
        err = ESP_ERR_NO_MEM;
    if (err != ESP_OK) {
        if (link->thermometer.initialized)
            thermometer_deinit(&link->thermometer);
        vSemaphoreDelete(state->task_stopped);
        vSemaphoreDelete(state->sample_mutex);
        free(state);
        memset(link, 0, sizeof(*link));
    }
    return err;
}

esp_err_t thermometer_link_deinit(thermometer_link_t *link)
{
    if (!link || !link->state || !link->thermometer.initialized)
        return ESP_ERR_INVALID_ARG;

    struct thermometer_link_state *state = link->state;
    xTaskNotifyGive(state->poll_task);
    if (xSemaphoreTake(state->task_stopped, portMAX_DELAY) != pdTRUE)
        return ESP_FAIL;
    vTaskDelete(state->poll_task);

    esp_err_t err = thermometer_deinit(&link->thermometer);
    if (err != ESP_OK)
        return err;

    vSemaphoreDelete(state->task_stopped);
    vSemaphoreDelete(state->sample_mutex);
    free(state);
    memset(link, 0, sizeof(*link));
    return err;
}
