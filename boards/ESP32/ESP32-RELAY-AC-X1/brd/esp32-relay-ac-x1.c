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
#include <relay-channel.h>
#include <relay-gpio.h>
#include <remote-hvac-relay-channel.h>

#define LED_SETTINGS_GR "LED"
#define RELAY_SETTINGS_GR "RELAY"
#define REMOTE_HVAC_RECEIVER_SETTINGS_GR "RMT"

static const char *TAG = "BSP";
static const char *led_state_labels[] = { [0] = "ON", [1] = "OFF", NULL };

#ifdef CONFIG_BSP_ENABLE_HVAC
enum relay_mode {
    RELAY_MODE_RELAY,
    RELAY_MODE_REMOTE_HVAC_SOURCE,
};

static const char *relay_mode_labels[] = {
    [RELAY_MODE_RELAY] = "RELAY",
    [RELAY_MODE_REMOTE_HVAC_SOURCE] = "REMOTE HVAC RELAY",
    NULL,
};

static setting_t relay_mode_settings[] = {
    { .id = "MODE",
      .label = "Relay mode",
      .type = SETTING_TYPE_ONEOF,
      .oneof = { .val = RELAY_MODE_RELAY, .def = RELAY_MODE_RELAY, .options = relay_mode_labels } },
    {},
};

static char      remote_hvac_receiver_shared_key[65];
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
    { .id = "TIMEOUT",
      .label = "Fail-off timeout (seconds)",
      .type = SETTING_TYPE_NUM,
      .num = { 10, 10, { 1, 3600 } } },
    {},
};
#endif

static setting_t led_settings[] = {
    { .id = "ONLINE",
      .label = "ONLINE STATE",
      .type = SETTING_TYPE_ONEOF,
      .oneof = { 0, 0, led_state_labels } },
    {} //last element
};

static const settings_group_t board_settings[] = {
    { .id = LED_SETTINGS_GR, .label = "Led settings", .settings = led_settings },
#ifdef CONFIG_BSP_ENABLE_HVAC
    { .id = RELAY_SETTINGS_GR, .label = "Relay settings", .settings = relay_mode_settings },
    { .id = REMOTE_HVAC_RECEIVER_SETTINGS_GR,
      .label = "Remote HVAC receiver",
      .settings = remote_hvac_receiver_settings },
#endif
    {}
};

static bsp_t brd_esp32_relay_ac_x1 = { .id = "ESP32-RELAY-AC-X1",
                                       .ver = "1.0",
                                       .settings_pack = board_settings };

bsp_t *const bsp = &brd_esp32_relay_ac_x1;

static supla_status_led_t *status_led;
static led_t              status_indicator_led;
static supla_channel_t    *relay_channel;
#ifdef CONFIG_BSP_ENABLE_HVAC
static supla_channel_t *remote_hvac_receiver_channel;
#endif
static relay_t             relay;
static relay_gpio_config_t relay_gpio_conf = {
    .gpio_num = GPIO_NUM_16,
    .active_high = true,
};

static void button_cb(button_t *btn, button_state_t state)
{
    TRelayChannel_Value relay_value = {};
    EventBits_t         bits = device_get_event_bits();
    switch (state) {
    case BUTTON_CLICKED:
        ESP_LOGI(TAG, "btn clicked");
#ifdef CONFIG_BSP_ENABLE_HVAC
        if (remote_hvac_receiver_channel)
            break;
#endif
        relay_value.hi = !supla_relay_channel_get_state(relay_channel);
        supla_relay_channel_set_local(relay_channel, &relay_value);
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

esp_err_t board_early_init(void)
{
    settings_nvs_read(bsp->settings_pack);
#ifdef CONFIG_BSP_ENABLE_HVAC
    remote_hvac_receiver_shared_key[sizeof(remote_hvac_receiver_shared_key) - 1] = '\0';
#endif
    return relay_gpio_init(&relay, &relay_gpio_conf);
}

esp_err_t board_supla_init(supla_dev_t *dev)
{
    setting_t *led_setting = settings_pack_find(bsp->settings_pack, LED_SETTINGS_GR, "ONLINE");
    const struct led_config gpio_led_conf = { .gpio = GPIO_NUM_23, .inv_logic = false };
    esp_err_t err = led_init(&status_indicator_led, &gpio_led_conf);
    if (err != ESP_OK)
        return err;

    static button_t config_btn_conf = {
        .gpio = GPIO_NUM_0, .callback = button_cb //
    };
    struct status_led_config led_conf = {
        .led = status_indicator_led,
        .online_set = led_setting ? led_setting->boolean.val : false //
    };
    struct relay_channel_config relay_channel_conf = {
        .relay = &relay,
        .default_function = SUPLA_CHANNELFNC_POWERSWITCH,
        .supported_functions = RELAY_CH_SUPPORTED_FUNC_BITS
    };

    button_init(&config_btn_conf);
    status_led = supla_status_led_init(dev, &led_conf);
    if (!status_led) {
        err = led_delete(status_indicator_led);
        if (err != ESP_OK)
            ESP_LOGE(TAG, "Failed to clean up status LED: %s", esp_err_to_name(err));
        status_indicator_led = NULL;
        return ESP_FAIL;
    }
#ifdef CONFIG_BSP_ENABLE_HVAC
    setting_t *mode_setting = settings_pack_find(bsp->settings_pack, RELAY_SETTINGS_GR, "MODE");
    bool       use_remote_hvac_source = mode_setting &&
                                  mode_setting->oneof.val == RELAY_MODE_REMOTE_HVAC_SOURCE;

    if (use_remote_hvac_source) {
        setting_t *group_id_setting =
            settings_pack_find(bsp->settings_pack, REMOTE_HVAC_RECEIVER_SETTINGS_GR, "ID");
        setting_t *key_setting =
            settings_pack_find(bsp->settings_pack, REMOTE_HVAC_RECEIVER_SETTINGS_GR, "KEY");
        setting_t *timeout_setting =
            settings_pack_find(bsp->settings_pack, REMOTE_HVAC_RECEIVER_SETTINGS_GR, "TIMEOUT");
        size_t key_length =
            key_setting && key_setting->text.val ?
                strnlen(key_setting->text.val, sizeof(remote_hvac_receiver_shared_key)) :
                0;

        if (!group_id_setting || group_id_setting->num.val <= 0 || !timeout_setting ||
            timeout_setting->num.val <= 0 || key_length < 16 || key_length > 64) {
            ESP_LOGW(TAG, "Remote HVAC receiver settings invalid; using regular relay channel");
        } else {
            const struct remote_hvac_relay_channel_config receiver_config = {
                .relay = &relay,
                .group_id = (uint32_t)group_id_setting->num.val,
                .shared_secret = key_setting->text.val,
                .fail_off_timeout_seconds = (uint32_t)timeout_setting->num.val,
            };
            remote_hvac_receiver_channel = remote_hvac_relay_channel_create(dev, &receiver_config);
            if (!remote_hvac_receiver_channel) {
                ESP_LOGE(TAG, "Failed to create remote HVAC receiver channel");
                return ESP_FAIL;
            }
        }

        if (remote_hvac_receiver_channel) {
            ESP_LOGI(TAG, "Registered GPIO16 as remote HVAC relay");
            return ESP_OK;
        }
    }
#endif

    relay_channel = supla_relay_channel_create(&relay_channel_conf);

    supla_dev_add_channel(dev, relay_channel);
    return ESP_OK;
}

esp_err_t board_on_config_mode_init(void)
{
#ifdef CONFIG_BSP_ENABLE_HVAC
    if (remote_hvac_receiver_channel)
        return remote_hvac_relay_channel_set_enabled(remote_hvac_receiver_channel, false);
#endif
    return ESP_OK;
}

esp_err_t board_on_config_mode_exit(void)
{
#ifdef CONFIG_BSP_ENABLE_HVAC
    if (remote_hvac_receiver_channel)
        return remote_hvac_relay_channel_set_enabled(remote_hvac_receiver_channel, true);
#endif
    return ESP_OK;
}
