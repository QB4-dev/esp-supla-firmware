#include "include/rollershutter.h"

esp_err_t rollershutter_init(rollershutter_t *shutter, const rollershutter_backend_t *backend,
                             void *context)
{
    if (!shutter || !backend || !backend->move ||
        !!backend->set_position != !!backend->set_listener)
        return ESP_ERR_INVALID_ARG;
    shutter->backend = backend;
    shutter->context = context;
    return ESP_OK;
}

bool rollershutter_has_positioning(const rollershutter_t *shutter)
{
    return shutter && shutter->backend && shutter->backend->set_position;
}

esp_err_t rollershutter_move(const rollershutter_t *shutter, rollershutter_motion_t motion)
{
    if (!shutter || !shutter->backend || motion < ROLLERSHUTTER_OPENING ||
        motion > ROLLERSHUTTER_CLOSING)
        return ESP_ERR_INVALID_ARG;
    return shutter->backend->move(shutter->context, motion);
}

esp_err_t rollershutter_set_position(const rollershutter_t *shutter, int position)
{
    if (!shutter || !shutter->backend || position < 0 || position > 100)
        return ESP_ERR_INVALID_ARG;
    if (!rollershutter_has_positioning(shutter))
        return ESP_ERR_NOT_SUPPORTED;
    return shutter->backend->set_position(shutter->context, position);
}

esp_err_t rollershutter_set_listener(const rollershutter_t      *shutter,
                                     rollershutter_position_cb_t callback, void *arg)
{
    if (!shutter || !shutter->backend)
        return ESP_ERR_INVALID_ARG;
    if (!rollershutter_has_positioning(shutter))
        return ESP_ERR_NOT_SUPPORTED;
    return shutter->backend->set_listener(shutter->context, callback, arg);
}
