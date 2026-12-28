#pragma once

#include <cct.h>
#include <relay.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

/** Indices stored in board settings. */
typedef enum {
    CCT_LAMPSMART_V3 = 0,
    CCT_LAMPSMART_V2 = 1,
    CCT_LAMPSMART_V1A = 2,
    CCT_LAMPSMART_V1B = 3,
} cct_lampsmart_variant_t;

typedef struct {
    cct_t             cct;
    void             *controller;
    relay_t          *power;
    SemaphoreHandle_t mutex;
} cct_lampsmart_t;

/** Optional power relay must be initialized, initially off and dedicated to this lamp. */
esp_err_t cct_lampsmart_init(cct_lampsmart_t *lamp, cct_lampsmart_variant_t variant,
                             uint32_t group_id, relay_t *power);
esp_err_t cct_lampsmart_configure(cct_lampsmart_t *lamp, cct_lampsmart_variant_t variant,
                                  uint32_t group_id);
esp_err_t cct_lampsmart_pair(cct_lampsmart_t *lamp);
esp_err_t cct_lampsmart_deinit(cct_lampsmart_t *lamp);
