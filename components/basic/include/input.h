#pragma once

#include <stdbool.h>
#include <esp_err.h>

typedef struct {
    esp_err_t (*read)(void *context, bool *high);
} input_backend_t;

/** One digital signal. The backend and context must outlive this instance. */
typedef struct {
    const input_backend_t *backend;
    void                  *context;
} input_t;

esp_err_t input_init(input_t *input, const input_backend_t *backend, void *context);
/** Read the physical level, without applying polarity or debounce. */
esp_err_t input_read(const input_t *input, bool *high);
esp_err_t input_deinit(input_t *input);
