/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "rollershutter-mp46.h"
#include <esp_log.h>

#define DP_MP46_MANUAL_CTRL 1
#define DP_MP46_PERCENT_CTRL 2
#define DP_MP46_CURRENT_POSITION 3
#define DP_MP46_MOTOR_DIRECTION 5
#define DP_MP46_PULL_TO_START 102

static const char *TAG = "RS-MP46";

static void mcu_event_handler(void *arg, esp_event_base_t base, int32_t event, void *data)
{
    rollershutter_mp46_t *drive = arg;
    if (event == TUYA_MCU_EVENT_CONFIG_REQUEST) {
        if (rollershutter_mp46_set_wifi_status(drive, WIFI_NOT_CONNECTED) != ESP_OK)
            ESP_LOGE(TAG, "Failed to update Wi-Fi status");
        if (drive->on_config)
            drive->on_config(drive->config_arg);
    } else if (event == TUYA_MCU_EVENT_DP_UPDATE) {
        const tuya_dp_t *dp = data;
        if (!dp || dp->id != DP_MP46_CURRENT_POSITION)
            return;
        if (dp->type != DP_TYPE_VALUE || dp->len != sizeof(dp->data.value) ||
            dp->data.value < 0 || dp->data.value > 100) {
            ESP_LOGE(TAG, "Invalid position report");
            return;
        }
        drive->listener(drive->listener_arg, 100 - dp->data.value);
    }
}

static esp_err_t set_listener(void *context, rollershutter_position_cb_t callback, void *arg)
{
    rollershutter_mp46_t *drive = context;
    if (drive->listener) {
        if (callback)
            return ESP_ERR_INVALID_STATE;
        esp_err_t err = esp_tuya_mcu_remove_handler(drive->mcu, mcu_event_handler);
        if (err != ESP_OK)
            return err;
    }
    drive->listener = callback;
    drive->listener_arg = arg;
    if (!callback)
        return ESP_OK;
    esp_err_t err = esp_tuya_mcu_add_handler(drive->mcu, mcu_event_handler, drive);
    if (err != ESP_OK) {
        drive->listener = NULL;
        drive->listener_arg = NULL;
    }
    return err;
}

static esp_err_t move(void *context, rollershutter_motion_t motion)
{
    rollershutter_mp46_t *drive = context;
    tuya_dp_t             dp;
    // Preserve the MP46 wiring: UP = 0, STOP = 1, DOWN = 2.
    uint8_t cmd = motion == ROLLERSHUTTER_STOPPED ? 1 : motion == ROLLERSHUTTER_OPENING ? 0 : 2;
    tuya_dp_set_enum(&dp, DP_MP46_MANUAL_CTRL, cmd);
    return esp_tuya_mcu_write_dp(drive->mcu, &dp);
}

static esp_err_t set_position(void *context, uint8_t position)
{
    rollershutter_mp46_t *drive = context;
    tuya_dp_t             dp;
    tuya_dp_set_value(&dp, DP_MP46_PERCENT_CTRL, 100 - position);
    return esp_tuya_mcu_write_dp(drive->mcu, &dp);
}

esp_err_t rollershutter_mp46_init(rollershutter_mp46_t *drive, const tuya_mcu_uart_config_t *uart,
                                  void (*on_config)(void *), void *arg)
{
    static const rollershutter_backend_t backend = {
        .move = move,
        .set_position = set_position,
        .set_listener = set_listener,
    };
    if (!drive || !uart)
        return ESP_ERR_INVALID_ARG;
    *drive = (rollershutter_mp46_t){
        .mcu = esp_tuya_mcu_init(uart),
        .on_config = on_config,
        .config_arg = arg,
    };
    if (!drive->mcu)
        return ESP_FAIL;
    return rollershutter_init(&drive->shutter, &backend, drive);
}

esp_err_t rollershutter_mp46_deinit(rollershutter_mp46_t *drive)
{
    if (!drive || !drive->mcu)
        return ESP_ERR_INVALID_ARG;
    if (drive->listener)
        return ESP_ERR_INVALID_STATE;
    esp_err_t err = esp_tuya_mcu_deinit(drive->mcu);
    *drive = (rollershutter_mp46_t){ 0 };
    return err;
}

esp_err_t rollershutter_mp46_set_wifi_status(rollershutter_mp46_t *drive, uint8_t status)
{
    if (!drive || !drive->mcu)
        return ESP_ERR_INVALID_ARG;
    return esp_tuya_mcu_write_wifi_status(drive->mcu, status);
}

esp_err_t rollershutter_mp46_set_direction(rollershutter_mp46_t *drive, bool inverted)
{
    if (!drive || !drive->mcu)
        return ESP_ERR_INVALID_ARG;
    tuya_dp_t dp;
    tuya_dp_set_enum(&dp, DP_MP46_MOTOR_DIRECTION, inverted ? 0 : 1);
    return esp_tuya_mcu_write_dp(drive->mcu, &dp);
}

esp_err_t rollershutter_mp46_set_pull_to_start(rollershutter_mp46_t *drive, bool enabled)
{
    if (!drive || !drive->mcu)
        return ESP_ERR_INVALID_ARG;
    tuya_dp_t dp;
    tuya_dp_set_bool(&dp, DP_MP46_PULL_TO_START, enabled);
    return esp_tuya_mcu_write_dp(drive->mcu, &dp);
}
