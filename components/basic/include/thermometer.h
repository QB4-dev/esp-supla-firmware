#ifndef THERMOMETER_H_
#define THERMOMETER_H_

#include <stdbool.h>
#include <esp_err.h>

/**
 * @brief Backend operations used by a thermometer instance.
 *
 * A backend must write every requested output. It may return
 * ESP_ERR_NOT_SUPPORTED when humidity is requested but unavailable. The
 * backend and context must remain valid until thermometer_deinit() succeeds.
 */
typedef struct thermometer_backend {
    esp_err_t (*read_measurements)(void *context, float *temperature_c,
                                   float *humidity_percent);
} thermometer_backend_t;

/**
 * @brief Caller-owned thermometer instance.
 *
 * Initialize the instance with thermometer_init() or a backend-specific
 * initializer. The API does not allocate memory.
 */
typedef struct thermometer {
    const thermometer_backend_t *backend;
    void *context;
    bool initialized;
} thermometer_t;

/**
 * @brief Initialize a thermometer with a caller-provided backend.
 *
 * @param thermometer Caller-owned thermometer storage.
 * @param backend Backend operations; must remain valid until deinitialization.
 * @param context Backend context passed to the read operation.
 * @return ESP_OK on success, or ESP_ERR_INVALID_ARG for invalid arguments.
 */
esp_err_t thermometer_init(thermometer_t *thermometer,
                           const thermometer_backend_t *backend, void *context);

/**
 * @brief Read the current temperature in degrees Celsius.
 *
 * @param thermometer Initialized thermometer instance.
 * @param temperature_c Output temperature in degrees Celsius.
 * @return ESP_OK on success, or an ESP-IDF/backend error code. A non-finite
 *         reading is reported as ESP_ERR_INVALID_RESPONSE.
 */
esp_err_t thermometer_read(thermometer_t *thermometer, float *temperature_c);

/**
 * @brief Read the current relative humidity.
 *
 * @param thermometer Initialized thermometer instance.
 * @param humidity_percent Output relative humidity in percent.
 * @return ESP_OK on success, ESP_ERR_NOT_SUPPORTED if humidity is unavailable,
 *         or an ESP-IDF/backend error code. A non-finite reading is reported
 *         as ESP_ERR_INVALID_RESPONSE.
 */
esp_err_t thermometer_read_humidity(thermometer_t *thermometer,
                                    float *humidity_percent);

/**
 * @brief Read temperature and relative humidity in one backend operation.
 *
 * Either output may be NULL if that measurement is not needed. At least one
 * output must be provided. Use this function when measurements must represent
 * the same sensor sample.
 *
 * @param thermometer Initialized thermometer instance.
 * @param temperature_c Optional output temperature in degrees Celsius.
 * @param humidity_percent Optional output relative humidity in percent.
 * @return ESP_OK on success, ESP_ERR_NOT_SUPPORTED if a requested measurement
 *         is unavailable, or an ESP-IDF/backend error code. Non-finite
 *         readings are reported as ESP_ERR_INVALID_RESPONSE.
 */
esp_err_t thermometer_read_measurements(thermometer_t *thermometer,
                                        float *temperature_c,
                                        float *humidity_percent);

/**
 * @brief Disconnect the backend from a thermometer instance.
 *
 * This does not free caller-owned storage or backend context.
 *
 * @param thermometer Initialized thermometer instance.
 * @return ESP_OK on success, or ESP_ERR_INVALID_ARG if the instance is invalid.
 */
esp_err_t thermometer_deinit(thermometer_t *thermometer);

#endif /* THERMOMETER_H_ */
