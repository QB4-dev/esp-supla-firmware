/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/thermometer-link.h"
#include <cJSON.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <math.h>
#include <string.h>

#if defined(CONFIG_MBEDTLS_CERTIFICATE_BUNDLE)
#include <esp_crt_bundle.h>
#endif

#define HTTP_TIMEOUT_MS 10000
#define MAX_RESPONSE_SIZE 1024

static const char *TAG = "thermometer-link";

struct http_response {
    char body[MAX_RESPONSE_SIZE + 1];
    size_t size;
    bool too_large;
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

    cJSON *connected = cJSON_GetObjectItem(root, "connected");
    cJSON *temperature = cJSON_GetObjectItem(root, "temperature");
    esp_err_t err = ESP_OK;
    if (!connected || connected->type != cJSON_True) {
        err = ESP_ERR_INVALID_STATE;
    } else if (!temperature || temperature->type != cJSON_Number ||
               !isfinite(temperature->valuedouble) ||
               !isfinite((float)temperature->valuedouble)) {
        err = ESP_ERR_INVALID_RESPONSE;
    } else {
        *temperature_c = (float)temperature->valuedouble;
    }

    cJSON_Delete(root);
    return err;
}

static esp_err_t fetch_temperature(const char *url, float *temperature_c)
{
    struct http_response response = { 0 };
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

static esp_err_t thermometer_link_read_measurements(void *context, float *temperature_c,
                                                    float *humidity_percent)
{
    thermometer_link_t *link = context;

    if (!link)
        return ESP_ERR_INVALID_ARG;
    if (humidity_percent)
        return ESP_ERR_NOT_SUPPORTED;
    if (!temperature_c)
        return ESP_ERR_INVALID_ARG;

    return fetch_temperature(link->url, temperature_c);
}

static const thermometer_backend_t thermometer_link_backend = {
    .read_measurements = thermometer_link_read_measurements,
};

esp_err_t thermometer_link_init(thermometer_link_t *link, const char *url)
{
    if (!link || !url || !url[0])
        return ESP_ERR_INVALID_ARG;

    memset(link, 0, sizeof(*link));
    link->url = url;
    esp_err_t err = thermometer_init(&link->thermometer, &thermometer_link_backend, link);
    if (err != ESP_OK)
        memset(link, 0, sizeof(*link));
    return err;
}

esp_err_t thermometer_link_deinit(thermometer_link_t *link)
{
    if (!link)
        return ESP_ERR_INVALID_ARG;

    esp_err_t err = thermometer_deinit(&link->thermometer);
    if (err == ESP_OK)
        memset(link, 0, sizeof(*link));
    return err;
}
