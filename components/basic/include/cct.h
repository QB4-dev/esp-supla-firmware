#pragma once

#include <rgbw.h>

typedef enum {
    CCT_SPLIT,      /**< Share brightness between the two outputs. */
    CCT_NORMALIZED, /**< Scale the dominant output to the requested brightness. */
} cct_mix_t;

typedef struct {
    esp_err_t (*set_levels)(void *context, uint16_t warm, uint16_t cold);
    uint16_t  max_level;
    cct_mix_t mix;
} cct_backend_t;

/** Caller-owned tunable white light, also usable as an RGBW_CCT or RGBW_DIMMER fixture. */
typedef struct {
    rgbw_t               light;
    const cct_backend_t *backend;
    void                *context;
} cct_t;

esp_err_t cct_init(cct_t *cct, const cct_backend_t *backend, void *context);
/** Both arguments are percentages. Temperature is 0 for warm and 100 for cold. */
esp_err_t cct_set(const cct_t *cct, uint8_t brightness, uint8_t temperature);
esp_err_t cct_deinit(cct_t *cct);
