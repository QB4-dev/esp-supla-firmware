#include "include/relay.h"
#include <string.h>

esp_err_t relay_init(relay_t *relay, const relay_backend_t *backend, void *context)
{
    esp_err_t rc;

    if (!relay || !backend || !backend->set_state || !backend->get_state)
        return ESP_ERR_INVALID_ARG;

    relay->backend = backend;
    relay->context = context;
    relay->state = false;
    relay->initialized = true;

    rc = relay_set_state(relay, false);
    if (rc != ESP_OK)
        memset(relay, 0, sizeof(*relay));
    return rc;
}

esp_err_t relay_set_state(relay_t *relay, bool is_on)
{
    esp_err_t rc;

    if (!relay || !relay->initialized || !relay->backend || !relay->backend->set_state)
        return ESP_ERR_INVALID_ARG;

    rc = relay->backend->set_state(relay->context, is_on);
    if (rc == ESP_OK)
        relay->state = is_on;
    return rc;
}

esp_err_t relay_on(relay_t *relay)
{
    return relay_set_state(relay, true);
}

esp_err_t relay_off(relay_t *relay)
{
    return relay_set_state(relay, false);
}

esp_err_t relay_get_state(relay_t *relay, bool *is_on)
{
    esp_err_t rc;

    if (!relay || !relay->initialized || !relay->backend || !relay->backend->get_state ||
        !is_on)
        return ESP_ERR_INVALID_ARG;

    rc = relay->backend->get_state(relay->context, is_on);
    if (rc == ESP_OK)
        relay->state = *is_on;
    return rc;
}

esp_err_t relay_toggle(relay_t *relay)
{
    bool      is_on;
    esp_err_t rc = relay_get_state(relay, &is_on);

    if (rc != ESP_OK)
        return rc;
    return relay_set_state(relay, !is_on);
}

esp_err_t relay_deinit(relay_t *relay)
{
    esp_err_t rc = relay_off(relay);

    if (rc == ESP_OK)
        memset(relay, 0, sizeof(*relay));
    return rc;
}
