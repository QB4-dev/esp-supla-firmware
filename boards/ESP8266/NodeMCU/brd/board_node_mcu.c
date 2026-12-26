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
#include <status-led.h>
#include <led.h>
#include <binary-sensor.h>
#include <rs-channel.h>
#include <rollershutter-relay.h>
#include <relay-gpio.h>

#ifdef CONFIG_BSP_NODE_MCU

static const char *TAG = "BSP";

#define COLOR_SETTINGS_GR "GR"

static setting_t out_settings[] = {
    { .id = "COLOR",
      .label = "MANUAL COLOR",
      .type = SETTING_TYPE_COLOR,
      .color = {
          .val = { .r = 0xFF, .g = 0xFF, .b = 0xFF },
          .def = { .r = 0xFF, .g = 0xFF, .b = 0xFF },
      } },
    {} //last element
};

static const settings_group_t board_settings[] = {
    { .id = COLOR_SETTINGS_GR, .label = "GROUP", .settings = out_settings },
    {}
};

static bsp_t brd_nodemcu = { .id = "NodeMCU", .ver = "1.0", .settings_pack = board_settings };

bsp_t *const bsp = &brd_nodemcu;

static supla_dev_t        *supla_dev;
static supla_status_led_t *status_led;
static led_t               status_indicator_led;
static supla_channel_t    *rs_channel;
static rollershutter_relay_t drive;
static relay_t             rs_open_relay;
static relay_t             rs_close_relay;
static relay_gpio_config_t rs_open_relay_config = {
    .gpio_num = GPIO_NUM_4,
    .active_high = true,
};
static relay_gpio_config_t rs_close_relay_config = {
    .gpio_num = GPIO_NUM_5,
    .active_high = true,
};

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
    esp_set_cpu_freq(ESP_CPU_FREQ_160M);
    settings_nvs_read(bsp->settings_pack);
    settings_pack_print(bsp->settings_pack);
    button_init(&btn);

    esp_err_t rc = relay_gpio_init(&rs_open_relay, &rs_open_relay_config);
    if (rc != ESP_OK)
        return rc;
    rc = relay_gpio_init(&rs_close_relay, &rs_close_relay_config);
    if (rc != ESP_OK) {
        relay_deinit(&rs_open_relay);
        return rc;
    }
    return rollershutter_relay_init(&drive, &rs_open_relay, &rs_close_relay);
}

esp_err_t board_supla_init(supla_dev_t *dev)
{
    const struct led_config gpio_led_conf = { .gpio = GPIO_NUM_2, .inv_logic = false };
    esp_err_t err = led_init(&status_indicator_led, &gpio_led_conf);
    if (err != ESP_OK)
        return err;

    struct status_led_config led_conf = {
        .led = status_indicator_led,
        .online_set = true //
    };

    struct rs_channel_config rs_channel_conf = {
        .shutter = &drive.shutter,
        .default_function = SUPLA_CHANNELFNC_CONTROLLINGTHEROLLERSHUTTER,
        .supported_functions = RS_CH_SUPPORTED_FUNC_BITS //
    };

    status_led = supla_status_led_init(dev, &led_conf);
    if (!status_led) {
        err = led_delete(status_indicator_led);
        if (err != ESP_OK)
            ESP_LOGE(TAG, "Failed to clean up status LED: %s", esp_err_to_name(err));
        status_indicator_led = NULL;
        return ESP_FAIL;
    }
    rs_channel = supla_rs_channel_create(&rs_channel_conf);
    if (!rs_channel)
        return ESP_FAIL;
    supla_channel_set_default_caption(rs_channel, "RS");

    supla_dev_add_channel(dev, rs_channel);
    //supla_dev_enable_notifications(dev, 0x00);

    supla_dev = dev; //store pointer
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
