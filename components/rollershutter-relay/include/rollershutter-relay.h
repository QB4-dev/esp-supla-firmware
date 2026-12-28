#pragma once

#include <relay.h>
#include <rollershutter.h>

typedef struct {
    rollershutter_t shutter;
    relay_t        *open;
    relay_t        *close;
} rollershutter_relay_t;

/** Both relays must be distinct, initialized and outlive the drive. */
esp_err_t rollershutter_relay_init(rollershutter_relay_t *drive, relay_t *open, relay_t *close);
