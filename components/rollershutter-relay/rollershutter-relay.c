#include "rollershutter-relay.h"

static esp_err_t move(void *context, rollershutter_motion_t motion)
{
    rollershutter_relay_t *drive = context;
    esp_err_t              err;

    // Never energize a direction unless the opposite relay is confirmed off.
    if (motion == ROLLERSHUTTER_OPENING) {
        err = relay_off(drive->close);
        return err == ESP_OK ? relay_on(drive->open) : err;
    }
    err = relay_off(drive->open);
    if (motion == ROLLERSHUTTER_CLOSING)
        return err == ESP_OK ? relay_on(drive->close) : err;
    esp_err_t close_err = relay_off(drive->close);
    return err == ESP_OK ? close_err : err;
}

static bool ready(const relay_t *relay)
{
    return relay && relay->initialized && relay->backend && relay->backend->set_state &&
           relay->backend->get_state;
}

esp_err_t rollershutter_relay_init(rollershutter_relay_t *drive, relay_t *open, relay_t *close)
{
    static const rollershutter_backend_t backend = { .move = move };
    if (!drive || open == close || !ready(open) || !ready(close))
        return ESP_ERR_INVALID_ARG;
    drive->open = open;
    drive->close = close;
    esp_err_t err = move(drive, ROLLERSHUTTER_STOPPED);
    return err == ESP_OK ? rollershutter_init(&drive->shutter, &backend, drive) : err;
}
