#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <esp_err.h>

typedef enum {
    ROLLERSHUTTER_OPENING = -1,
    ROLLERSHUTTER_STOPPED = 0,
    ROLLERSHUTTER_CLOSING = 1,
} rollershutter_motion_t;

/** Positions are percent closed: 0 fully open, 100 fully closed. */
typedef void (*rollershutter_position_cb_t)(void *arg, uint8_t position);

typedef struct {
    esp_err_t (*move)(void *context, rollershutter_motion_t motion);
    /** Native positioning requires both operations. Leave both NULL for timed drives. */
    esp_err_t (*set_position)(void *context, uint8_t position);
    /** Passing NULL must detach the callback before returning. */
    esp_err_t (*set_listener)(void *context, rollershutter_position_cb_t callback, void *arg);
} rollershutter_backend_t;

typedef struct {
    const rollershutter_backend_t *backend;
    void                          *context;
} rollershutter_t;

esp_err_t rollershutter_init(rollershutter_t *shutter, const rollershutter_backend_t *backend,
                             void *context);
bool      rollershutter_has_positioning(const rollershutter_t *shutter);
esp_err_t rollershutter_move(const rollershutter_t *shutter, rollershutter_motion_t motion);
esp_err_t rollershutter_set_position(const rollershutter_t *shutter, int position);
esp_err_t rollershutter_set_listener(const rollershutter_t      *shutter,
                                     rollershutter_position_cb_t callback, void *arg);
