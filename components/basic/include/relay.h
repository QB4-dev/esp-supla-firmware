#ifndef RELAY_H_
#define RELAY_H_

#include <stdbool.h>
#include <esp_err.h>

/**
 * @brief Backend operations used by a relay instance.
 *
 * The backend and context must remain valid until relay_deinit() succeeds.
 */
typedef struct relay_backend {
    esp_err_t (*set_state)(void *context, bool is_on);
    esp_err_t (*get_state)(void *context, bool *is_on);
} relay_backend_t;

/**
 * @brief Caller-owned relay instance.
 *
 * Allocate this structure in static or caller-managed storage and initialize
 * it with relay_init() or a backend-specific initializer. The API does not
 * allocate memory.
 */
typedef struct relay {
    const relay_backend_t *backend;
    void *context;
    bool state;
    bool initialized;
} relay_t;

/**
 * @brief Initialize a relay with a caller-provided backend.
 *
 * The relay is initialized in the OFF state. Both backend callbacks are
 * required.
 *
 * @param relay Caller-owned relay storage.
 * @param backend Backend operations; must remain valid until deinitialization.
 * @param context Backend context passed to each operation.
 * @return ESP_OK on success, or ESP_ERR_INVALID_ARG/another backend error.
 */
esp_err_t relay_init(relay_t *relay, const relay_backend_t *backend, void *context);

/**
 * @brief Turn the relay on.
 *
 * @param relay Initialized relay instance.
 * @return ESP_OK on success, or an ESP-IDF/backend error code.
 */
esp_err_t relay_on(relay_t *relay);

/**
 * @brief Turn the relay off.
 *
 * @param relay Initialized relay instance.
 * @return ESP_OK on success, or an ESP-IDF/backend error code.
 */
esp_err_t relay_off(relay_t *relay);

/**
 * @brief Set the relay to the requested state.
 *
 * @param relay Initialized relay instance.
 * @param is_on true to turn the relay on, false to turn it off.
 * @return ESP_OK on success, or an ESP-IDF/backend error code.
 */
esp_err_t relay_set_state(relay_t *relay, bool is_on);

/**
 * @brief Invert the current relay state.
 *
 * The backend is queried for the current state before changing it.
 *
 * @param relay Initialized relay instance.
 * @return ESP_OK on success, or an ESP-IDF/backend error code.
 */
esp_err_t relay_toggle(relay_t *relay);

/**
 * @brief Read the current relay state from its backend.
 *
 * @param relay Initialized relay instance.
 * @param is_on Output pointer receiving true when the relay is on.
 * @return ESP_OK on success, ESP_ERR_INVALID_ARG for invalid arguments, or a
 *         backend error code.
 */
esp_err_t relay_get_state(relay_t *relay, bool *is_on);

/**
 * @brief Turn the relay off and release its backend association.
 *
 * This does not free the caller-owned relay storage.
 *
 * @param relay Initialized relay instance.
 * @return ESP_OK on success, or an ESP-IDF/backend error code.
 */
esp_err_t relay_deinit(relay_t *relay);

#endif /* RELAY_H_ */
