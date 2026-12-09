/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include <sdkconfig.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "freertos/event_groups.h"
#include <string.h>

#include <board.h>
#include <button.h>
#include <status-led.h>
#include <hvac-thermostat-channel.h>
#include <thermometer-channel.h>
#include <relay-gpio.h>
#include <remote-hvac-relay-channel.h>

#ifdef CONFIG_BSP_NODE_MCU

static const char *TAG = "BSP";

#define REMOTE_HVAC_RECEIVER_SETTINGS_GR "RMT"

static char remote_hvac_receiver_shared_key[65];
static setting_t remote_hvac_receiver_settings[] = {
    { .id = "ID",
      .label = "Remote HVAC group ID",
      .type = SETTING_TYPE_NUM,
      .num = { 1, 1, { 1, 2147483647 } } },
    { .id = "KEY",
      .label = "Remote HVAC shared key (16-64 bytes)",
      .type = SETTING_TYPE_TEXT,
      .text = { .val = remote_hvac_receiver_shared_key,
                .def = "",
                .len = sizeof(remote_hvac_receiver_shared_key) } },
    { .id = "TO",
      .label = "Fail-off timeout (seconds)",
      .type = SETTING_TYPE_NUM,
      .num = { 10, 10, { 1, 3600 } } },
    {},
};

static const settings_group_t board_settings[] = {
    { .id = REMOTE_HVAC_RECEIVER_SETTINGS_GR,
      .label = "Remote HVAC receiver",
      .settings = remote_hvac_receiver_settings },
    {},
};

static bsp_t brd_nodemcu = { .id = "NodeMCU", .ver = "1.0", .settings_pack = board_settings };

bsp_t *const bsp = &brd_nodemcu;

static supla_dev_t     *supla_dev;
static supla_channel_t *remote_hvac_receiver_channel;

static relay_t heater_relay;
static relay_gpio_config_t heater_relay_gpio_config = {
    .gpio_num = GPIO_NUM_2,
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
    remote_hvac_receiver_shared_key[sizeof(remote_hvac_receiver_shared_key) - 1] = '\0';
    settings_pack_print(bsp->settings_pack);
    button_init(&btn);
    return relay_gpio_init(&heater_relay, &heater_relay_gpio_config);
}

esp_err_t board_supla_init(supla_dev_t *dev)
{
    supla_dev = dev; //store pointer

    setting_t *group_id_setting =
        settings_pack_find(bsp->settings_pack, REMOTE_HVAC_RECEIVER_SETTINGS_GR, "ID");
    setting_t *key_setting =
        settings_pack_find(bsp->settings_pack, REMOTE_HVAC_RECEIVER_SETTINGS_GR, "KEY");
    setting_t *timeout_setting =
        settings_pack_find(bsp->settings_pack, REMOTE_HVAC_RECEIVER_SETTINGS_GR, "TO");

    size_t key_length =
        key_setting && key_setting->text.val ?
            strnlen(key_setting->text.val, sizeof(remote_hvac_receiver_shared_key)) :
            0;
    if (!group_id_setting || group_id_setting->num.val <= 0 || !timeout_setting ||
        timeout_setting->num.val <= 0 || key_length < 16 || key_length > 64) {
        ESP_LOGW(TAG, "Remote HVAC receiver settings invalid; receiver channel not registered");
    } else {
        const struct remote_hvac_relay_channel_config receiver_config = {
            .relay = &heater_relay,
            .group_id = (uint32_t)group_id_setting->num.val,
            .shared_secret = key_setting->text.val,
            .fail_off_timeout_seconds = (uint32_t)timeout_setting->num.val,
        };
        remote_hvac_receiver_channel = remote_hvac_relay_channel_create(dev, &receiver_config);
        if (!remote_hvac_receiver_channel)
            ESP_LOGE(TAG, "Failed to create remote HVAC receiver channel");
    }

    ESP_LOGI(TAG, "board init completed OK");
    return ESP_OK;
}

esp_err_t board_on_config_mode_init(void)
{
    if (remote_hvac_receiver_channel)
        return remote_hvac_relay_channel_set_enabled(remote_hvac_receiver_channel, false);
    return relay_off(&heater_relay);
}

esp_err_t board_on_config_mode_exit(void)
{
    if (remote_hvac_receiver_channel)
        return remote_hvac_relay_channel_set_enabled(remote_hvac_receiver_channel, true);
    return ESP_OK;
}

#endif
