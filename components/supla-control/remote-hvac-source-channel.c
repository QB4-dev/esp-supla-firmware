#include "include/remote-hvac-source-channel.h"

#include "supla-hvac-source-internal.h"

#include <stdlib.h>
#include <string.h>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <hvac-source-protocol.h>
#include <hvac-source-tx.h>

#define DEFAULT_POLL_INTERVAL_MS 1000
#define MICROSECONDS_PER_SECOND 1000000LL

static const char *TAG = "REMOTE_HVAC_SOURCE";

struct remote_hvac_thermostat {
    supla_channel_t               *channel;
    struct remote_hvac_thermostat *next;
};

struct remote_hvac_source_state {
    supla_hvac_source_channel_t    api;
    supla_channel_t               *channel;
    struct remote_hvac_thermostat *thermostats;
    hvac_source_tx_t               tx;
    uint32_t                       poll_interval_ms;
    uint64_t                       enable_delay_us;
    int64_t                        demand_started_us;
    esp_timer_handle_t             timer;
    SemaphoreHandle_t              mutex;
    bool                           enabled;
    bool                           enable_delay_pending;
    bool                           output_on;
    bool                           value_valid;
    bool                           reported_output_on;
    bool                           poll_timer_deleted;
};

static const supla_hvac_source_backend_t remote_hvac_source_backend = {
    .move_thermostat = remote_hvac_source_channel_move_thermostat,
};

static int remote_hvac_source_id(const struct remote_hvac_source_state *state)
{
    return state && state->channel ? supla_channel_get_assigned_number(state->channel) : -1;
}

static bool remote_hvac_is_thermostat(supla_channel_t *channel)
{
    supla_channel_config_t config;
    return channel && supla_channel_get_config(channel, &config) == SUPLA_RESULT_TRUE &&
           config.type == SUPLA_CHANNELTYPE_HVAC &&
           config.default_function == SUPLA_CHANNELFNC_HVAC_THERMOSTAT &&
           (config.supported_functions & SUPLA_BIT_FUNC_HVAC_THERMOSTAT);
}

static struct remote_hvac_source_state *remote_hvac_source_from_channel(supla_channel_t *channel)
{
    supla_channel_config_t config;
    if (!channel || supla_channel_get_config(channel, &config) != SUPLA_RESULT_TRUE ||
        config.type != SUPLA_CHANNELTYPE_RELAY ||
        config.default_function != SUPLA_CHANNELFNC_HEATORCOLDSOURCESWITCH ||
        !(config.supported_functions & SUPLA_BIT_FUNC_HEATORCOLDSOURCESWITCH))
        return NULL;

    struct remote_hvac_source_state *state = supla_channel_get_data(channel);
    return state && state->channel == channel ? state : NULL;
}

bool remote_hvac_source_channel_is_valid(supla_channel_t *channel)
{
    return remote_hvac_source_from_channel(channel) != NULL;
}

static esp_err_t remote_hvac_source_publish_locked(struct remote_hvac_source_state *state,
                                                   bool                             force)
{
    if (!force && state->value_valid && state->reported_output_on == state->output_on)
        return ESP_OK;

    TRelayChannel_Value value = { .hi = state->output_on ? 1 : 0 };
    if (supla_channel_set_relay_value(state->channel, &value) != SUPLA_RESULT_TRUE) {
        ESP_LOGE(TAG, "ch[%d]: failed to publish source state", remote_hvac_source_id(state));
        return ESP_FAIL;
    }
    state->reported_output_on = state->output_on;
    state->value_valid = true;
    return ESP_OK;
}

static esp_err_t remote_hvac_source_send_locked(struct remote_hvac_source_state *state,
                                                bool                             enabled)
{
    return hvac_source_set_state(&state->tx.source, enabled);
}

static esp_err_t remote_hvac_source_refresh_locked(struct remote_hvac_source_state *state)
{
    bool any_heating = false;
    for (struct remote_hvac_thermostat *thermostat = state->thermostats; thermostat;
         thermostat = thermostat->next) {
        THVACValue value = {};
        int        rc = supla_channel_get_value(thermostat->channel, &value, sizeof(value));
        if (rc != SUPLA_RESULT_TRUE) {
            ESP_LOGE(TAG, "ch[%d]: failed to read thermostat channel %d value: %d",
                     remote_hvac_source_id(state),
                     supla_channel_get_assigned_number(thermostat->channel), rc);
            return ESP_FAIL;
        }
        any_heating |= (value.Flags & SUPLA_HVAC_VALUE_FLAG_HEATING) != 0;
    }

    if (any_heating && !state->output_on && state->enable_delay_us > 0) {
        int64_t now_us = esp_timer_get_time();
        if (!state->enable_delay_pending) {
            state->enable_delay_pending = true;
            state->demand_started_us = now_us;
            return remote_hvac_source_publish_locked(state, false);
        }
        if ((uint64_t)(now_us - state->demand_started_us) < state->enable_delay_us)
            return ESP_OK;
    } else {
        state->enable_delay_pending = false;
    }

    if (any_heating == state->output_on)
        return remote_hvac_source_publish_locked(state, false);

    state->enable_delay_pending = false;
    esp_err_t err = remote_hvac_source_send_locked(state, any_heating);
    if (err != ESP_OK)
        return err;
    state->output_on = any_heating;
    ESP_LOGI(TAG, "ch[%d]: remote source %s", remote_hvac_source_id(state),
             any_heating ? "ON" : "OFF");
    return remote_hvac_source_publish_locked(state, false);
}

static void remote_hvac_source_poll(void *arg)
{
    struct remote_hvac_source_state *state = arg;
    if (xSemaphoreTake(state->mutex, portMAX_DELAY) != pdTRUE) {
        ESP_LOGE(TAG, "ch[%d]: failed to lock source state", remote_hvac_source_id(state));
        return;
    }
    if (state->enabled) {
        esp_err_t err = remote_hvac_source_refresh_locked(state);
        if (err != ESP_OK)
            ESP_LOGE(TAG, "ch[%d]: failed to update remote source: %s",
                     remote_hvac_source_id(state), esp_err_to_name(err));
    }
    xSemaphoreGive(state->mutex);
}

static int remote_hvac_source_set_value(supla_channel_t          *channel,
                                        TSD_SuplaChannelNewValue *new_value)
{
    if (!channel || !new_value)
        return SUPLA_RESULT_FALSE;
    const TRelayChannel_Value *value = (const TRelayChannel_Value *)new_value->value;
    ESP_LOGI(TAG, "ch[%d] remote HVAC source set: %s", supla_channel_get_assigned_number(channel),
             value->hi ? "ON" : "OFF");
    return SUPLA_RESULTCODE_TRUE;
}

static struct remote_hvac_thermostat **
remote_hvac_find_thermostat(struct remote_hvac_source_state *state, supla_channel_t *channel)
{
    struct remote_hvac_thermostat **link = &state->thermostats;
    while (*link && (*link)->channel != channel)
        link = &(*link)->next;
    return link;
}

static void remote_hvac_refresh_after_move(struct remote_hvac_source_state *state)
{
    if (state && state->enabled) {
        esp_err_t err = remote_hvac_source_refresh_locked(state);
        if (err != ESP_OK)
            ESP_LOGE(TAG, "ch[%d]: failed to refresh after thermostat reassignment: %s",
                     remote_hvac_source_id(state), esp_err_to_name(err));
    }
}

esp_err_t remote_hvac_source_channel_move_thermostat(supla_channel_t *old_source_channel,
                                                     supla_channel_t *new_source_channel,
                                                     supla_channel_t *thermostat_channel)
{
    struct remote_hvac_source_state *old_source =
        old_source_channel ? remote_hvac_source_from_channel(old_source_channel) : NULL;
    struct remote_hvac_source_state *new_source =
        new_source_channel ? remote_hvac_source_from_channel(new_source_channel) : NULL;
    struct remote_hvac_thermostat *new_link = NULL;

    if (!remote_hvac_is_thermostat(thermostat_channel) || (old_source_channel && !old_source) ||
        (new_source_channel && !new_source))
        return ESP_ERR_INVALID_ARG;

    supla_dev_t *device = supla_channel_get_assigned_device(thermostat_channel);
    if (!device ||
        (old_source_channel && supla_channel_get_assigned_device(old_source_channel) != device) ||
        (new_source_channel && supla_channel_get_assigned_device(new_source_channel) != device))
        return ESP_ERR_INVALID_STATE;
    if (old_source_channel == new_source_channel)
        return ESP_OK;

    if (new_source) {
        new_link = calloc(1, sizeof(*new_link));
        if (!new_link)
            return ESP_ERR_NO_MEM;
        new_link->channel = thermostat_channel;
    }

    struct remote_hvac_source_state *first = old_source;
    struct remote_hvac_source_state *second = new_source;
    if (first && second &&
        supla_channel_get_assigned_number(first->channel) >
            supla_channel_get_assigned_number(second->channel)) {
        first = new_source;
        second = old_source;
    }
    if (first && xSemaphoreTake(first->mutex, portMAX_DELAY) != pdTRUE) {
        free(new_link);
        return ESP_ERR_TIMEOUT;
    }
    if (second && xSemaphoreTake(second->mutex, portMAX_DELAY) != pdTRUE) {
        if (first)
            xSemaphoreGive(first->mutex);
        free(new_link);
        return ESP_ERR_TIMEOUT;
    }

    struct remote_hvac_thermostat **old_link =
        old_source ? remote_hvac_find_thermostat(old_source, thermostat_channel) : NULL;
    struct remote_hvac_thermostat *existing_new =
        new_source ? *remote_hvac_find_thermostat(new_source, thermostat_channel) : NULL;
    if (old_link && *old_link) {
        struct remote_hvac_thermostat *moved = *old_link;
        *old_link = moved->next;
        if (new_source) {
            if (existing_new) {
                free(moved);
            } else {
                moved->next = new_source->thermostats;
                new_source->thermostats = moved;
                free(new_link);
                new_link = NULL;
            }
        } else {
            free(moved);
        }
    } else if (new_source && !existing_new) {
        new_link->next = new_source->thermostats;
        new_source->thermostats = new_link;
        new_link = NULL;
    }

    remote_hvac_refresh_after_move(old_source);
    if (new_source != old_source)
        remote_hvac_refresh_after_move(new_source);
    if (second)
        xSemaphoreGive(second->mutex);
    if (first)
        xSemaphoreGive(first->mutex);
    free(new_link);
    return ESP_OK;
}

supla_channel_t *
remote_hvac_source_channel_create(supla_dev_t                                    *device,
                                  const struct remote_hvac_source_channel_config *config)
{
    if (!device || !config || config->group_id == 0 || !config->shared_secret)
        return NULL;
    size_t key_len = strnlen(config->shared_secret, HVAC_SOURCE_PROTOCOL_KEY_MAX_LEN + 1);
    if (key_len < HVAC_SOURCE_PROTOCOL_KEY_MIN_LEN || key_len > HVAC_SOURCE_PROTOCOL_KEY_MAX_LEN)
        return NULL;

    struct remote_hvac_source_state *state = calloc(1, sizeof(*state));
    if (!state)
        return NULL;
    state->poll_interval_ms = config->poll_interval_ms ? config->poll_interval_ms :
                                                         DEFAULT_POLL_INTERVAL_MS;
    state->enable_delay_us = (uint64_t)config->enable_delay_seconds * MICROSECONDS_PER_SECOND;

    hvac_source_tx_config_t tx_config = {
        .group_id = config->group_id,
        .key = (const uint8_t *)config->shared_secret,
        .key_len = key_len,
        .port = config->port,
        .heartbeat_interval_ms = config->heartbeat_interval_ms,
    };
    esp_err_t err = hvac_source_tx_init(&state->tx, &tx_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize UDP source backend: %s", esp_err_to_name(err));
        free(state);
        return NULL;
    }

    state->mutex = xSemaphoreCreateMutex();
    if (!state->mutex) {
        esp_err_t cleanup_err = hvac_source_tx_deinit(&state->tx);
        if (cleanup_err != ESP_OK)
            ESP_LOGE(TAG, "Failed to release UDP source backend: %s", esp_err_to_name(cleanup_err));
        free(state);
        return NULL;
    }

    esp_timer_create_args_t timer_args = {
        .callback = remote_hvac_source_poll,
        .arg = state,
        .name = "remote_hvac_src",
    };
    err = esp_timer_create(&timer_args, &state->timer);
    if (err != ESP_OK) {
        esp_err_t cleanup_err = hvac_source_tx_deinit(&state->tx);
        if (cleanup_err != ESP_OK)
            ESP_LOGE(TAG, "Failed to release UDP source backend: %s", esp_err_to_name(cleanup_err));
        vSemaphoreDelete(state->mutex);
        free(state);
        return NULL;
    }

    const supla_channel_config_t channel_config = {
        .type = SUPLA_CHANNELTYPE_RELAY,
        .supported_functions = SUPLA_BIT_FUNC_HEATORCOLDSOURCESWITCH,
        .default_function = SUPLA_CHANNELFNC_HEATORCOLDSOURCESWITCH,
        .default_caption = "Remote HVAC Source",
        .on_set_value = remote_hvac_source_set_value,
    };
    supla_channel_t *channel = supla_channel_create(&channel_config);
    if (!channel) {
        esp_timer_delete(state->timer);
        esp_err_t cleanup_err = hvac_source_tx_deinit(&state->tx);
        if (cleanup_err != ESP_OK)
            ESP_LOGE(TAG, "Failed to release UDP source backend: %s", esp_err_to_name(cleanup_err));
        vSemaphoreDelete(state->mutex);
        free(state);
        return NULL;
    }
    state->channel = channel;
    supla_hvac_source_register(channel, &state->api, &remote_hvac_source_backend);

    if (supla_dev_add_channel(device, channel) != SUPLA_RESULT_TRUE) {
        supla_channel_set_data(channel, NULL);
        supla_channel_free(channel);
        esp_timer_delete(state->timer);
        esp_err_t cleanup_err = hvac_source_tx_deinit(&state->tx);
        if (cleanup_err != ESP_OK)
            ESP_LOGE(TAG, "Failed to release UDP source backend: %s", esp_err_to_name(cleanup_err));
        vSemaphoreDelete(state->mutex);
        free(state);
        return NULL;
    }
    return channel;
}

esp_err_t remote_hvac_source_channel_set_enabled(supla_channel_t *channel, bool enabled)
{
    struct remote_hvac_source_state *state = remote_hvac_source_from_channel(channel);
    if (!state)
        return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(state->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;

    if (enabled && state->poll_timer_deleted) {
        xSemaphoreGive(state->mutex);
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = ESP_OK;
    if (!enabled) {
        state->enabled = false;
        state->enable_delay_pending = false;
        esp_err_t stop_err =
            state->poll_timer_deleted ? ESP_OK : esp_timer_stop(state->timer);
        if (stop_err == ESP_ERR_INVALID_STATE)
            stop_err = ESP_OK;
        esp_err_t send_err = remote_hvac_source_send_locked(state, false);
        state->output_on = false;
        esp_err_t publish_err = remote_hvac_source_publish_locked(state, true);
        err = send_err != ESP_OK ? send_err : (publish_err != ESP_OK ? publish_err : stop_err);
    } else {
        if (state->enabled) {
            xSemaphoreGive(state->mutex);
            return ESP_OK;
        }
        state->enabled = true;
        state->value_valid = false;
        err = remote_hvac_source_refresh_locked(state);
        if (err == ESP_OK)
            err = esp_timer_start_periodic(state->timer, (uint64_t)state->poll_interval_ms * 1000);
        if (err != ESP_OK) {
            state->enabled = false;
            state->enable_delay_pending = false;
            esp_timer_stop(state->timer);
            esp_err_t off_err = remote_hvac_source_send_locked(state, false);
            state->output_on = false;
            if (off_err != ESP_OK)
                ESP_LOGE(TAG, "ch[%d]: failed to send OFF after enable error: %s",
                         remote_hvac_source_id(state), esp_err_to_name(off_err));
            esp_err_t publish_err = remote_hvac_source_publish_locked(state, true);
            if (publish_err != ESP_OK)
                ESP_LOGE(TAG, "ch[%d]: failed to publish OFF after enable error: %s",
                         remote_hvac_source_id(state), esp_err_to_name(publish_err));
        }
    }

    xSemaphoreGive(state->mutex);
    return err;
}

esp_err_t remote_hvac_source_channel_delete(supla_channel_t *channel)
{
    struct remote_hvac_source_state *state = remote_hvac_source_from_channel(channel);
    if (!state)
        return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(state->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    bool has_thermostats = state->thermostats != NULL;
    xSemaphoreGive(state->mutex);
    if (has_thermostats)
        return ESP_ERR_INVALID_STATE;

    esp_err_t err = remote_hvac_source_channel_set_enabled(channel, false);
    if (err != ESP_OK)
        return err;
    if (!state->poll_timer_deleted) {
        err = esp_timer_delete(state->timer);
        if (err != ESP_OK)
            return err;
        state->poll_timer_deleted = true;
    }
    err = hvac_source_tx_deinit(&state->tx);
    if (err != ESP_OK && state->tx.private_state)
        return err;
    supla_channel_set_data(channel, NULL);
    vSemaphoreDelete(state->mutex);
    free(state);
    return err;
}
