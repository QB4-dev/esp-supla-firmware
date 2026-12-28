/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include <sdkconfig.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "freertos/event_groups.h"

#include <board.h>
#include <button.h>
#include <rs-channel.h>
#include <rollershutter-mp46.h>

#define MOTOR_SETTINGS_GR "MOTOR"

#ifdef CONFIG_BSP_MP46WIFI

static const char *TAG = "BSP";

static setting_t motor_settings[] = {
    { .id = "INV", .label = "INVERTED", .type = SETTING_TYPE_BOOL, .boolean = { true, true } },
    { .id = "PTS", .label = "PULL TO START", .type = SETTING_TYPE_BOOL, .boolean = { true, true } },
    {} //last element
};

static const settings_group_t board_settings_pack[] = {
    { .id = MOTOR_SETTINGS_GR, .label = "MOTOR", .settings = motor_settings },
    {}
};

static bsp_t brd_nodemcu = { .id = "MP46WiFi", //
                             .ver = "1.0",
                             .settings_pack = board_settings_pack };

bsp_t *const bsp = &brd_nodemcu;

static rollershutter_mp46_t drive;

static void on_config_request(void *arg)
{
    supla_dev_enter_config_mode(arg);
}

static esp_err_t settings_handler(const settings_group_t *settings, void *arg)
{
    setting_t *inv = settings_pack_find(bsp->settings_pack, MOTOR_SETTINGS_GR, "INV");
    setting_t *pts = settings_pack_find(bsp->settings_pack, MOTOR_SETTINGS_GR, "PTS");

    esp_err_t err = rollershutter_mp46_set_direction(arg, inv ? inv->boolean.val : false);
    if (err != ESP_OK)
        return err;
    return rollershutter_mp46_set_pull_to_start(arg, pts ? pts->boolean.val : true);
}

static void button_cb(button_t *btn, button_state_t state)
{
    EventBits_t bits = device_get_event_bits();
    switch (state) {
    case BUTTON_CLICKED:
        ESP_LOGI(TAG, "btn clicked");
        break;
    case BUTTON_PRESSED_LONG:
        ESP_LOGI(TAG, "btn pressed long");
        if (!(bits & DEVICE_CONFIG_EVENT_BIT))
            device_init_config();
        else
            device_exit_config();
        break;
    default:
        break;
    }
}

static button_t btn = { .gpio = GPIO_NUM_0, .callback = button_cb };

esp_err_t board_early_init(void)
{
    settings_nvs_read(bsp->settings_pack);
    settings_pack_print(bsp->settings_pack);
    return ESP_OK;
}

esp_err_t board_supla_init(supla_dev_t *dev)
{
    const tuya_mcu_uart_config_t uart = TUYA_MCU_CONFIG_DEFAULT();
    const struct rs_channel_config rs_channel_conf = {
        .shutter = &drive.shutter,
        .default_function = SUPLA_CHANNELFNC_CURTAIN,
        .supported_functions = SUPLA_BIT_FUNC_CURTAIN,
    };

    button_init(&btn);
    esp_err_t err = rollershutter_mp46_init(&drive, &uart, on_config_request, dev);
    if (err != ESP_OK)
        return err;
    supla_channel_t *rs_channel = supla_rs_channel_create(&rs_channel_conf);
    if (!rs_channel || supla_dev_add_channel(dev, rs_channel) != SUPLA_RESULT_TRUE) {
        if (rs_channel)
            supla_rs_channel_delete(rs_channel);
        err = rollershutter_mp46_deinit(&drive);
        return err == ESP_OK ? ESP_FAIL : err;
    }
    err = settings_handler_register(settings_handler, &drive);
    if (err != ESP_OK)
        return err;
    ESP_LOGI(TAG, "board init completed OK");
    return ESP_OK;
}

esp_err_t board_on_config_mode_init(void)
{
    return ESP_OK;
}

esp_err_t board_on_config_mode_exit(void)
{
    return ESP_OK;
}

#endif
