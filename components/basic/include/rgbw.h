#pragma once

#include <stdint.h>
#include <esp_err.h>

typedef enum {
    RGBW_DIMMER,
    RGBW_RGB,
    RGBW_RGB_WHITE,
    RGBW_CCT,
    RGBW_RGB_CCT,
} rgbw_mode_t;

/** Logical light command. RGB is 0..255, all other values are percentages.
 * Temperature is the cold-white fraction (0 = warm, 100 = cold). */
typedef struct {
    rgbw_mode_t mode;
    uint8_t     red, green, blue;
    uint8_t     color_brightness, brightness, temperature;
} rgbw_value_t;

typedef struct {
    esp_err_t (*set)(void *context, const rgbw_value_t *value);
} rgbw_backend_t;

/** One logical fixture or dimmer. Backend and context are caller-owned. */
typedef struct {
    const rgbw_backend_t *backend;
    void                 *context;
} rgbw_t;

esp_err_t rgbw_init(rgbw_t *light, const rgbw_backend_t *backend, void *context);
esp_err_t rgbw_validate(const rgbw_value_t *value);
esp_err_t rgbw_set(const rgbw_t *light, const rgbw_value_t *value);
esp_err_t rgbw_deinit(rgbw_t *light);
