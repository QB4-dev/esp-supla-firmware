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
#include <rgbw-pca9632.h>
#include <rgbw-channel.h>

#ifdef CONFIG_BSP_ESP01_RGBW_v1_0

static const char *TAG = "BSP";

#define MODE_SETTINGS_GR "MODE"
#define COLOR_SETTINGS_GR "COLOR"
#define CCT_SETTINGS_GR "CCT"

#define OUT_MODE_RGBW_CCT 0
#define OUT_MODE_4xDIMMER 1

static const char *mode_labels[] = {
    "RGBW/CCT", "4xDIMMER",
    NULL //last
};

static const char *rgbw_map_labels[] = {
    [RGBW_MAP_RGBW] = "RGBW", [RGBW_MAP_GBRW] = "GBRW", [RGBW_MAP_GRBW] = "GRBW",
    [RGBW_MAP_GRWB] = "GRWB", [RGBW_MAP_BRGW] = "BRGW", NULL //last
};

static const char *cct_map_labels[] = {
    [CCT_MAP_WWCC] = "WWCC",
    [CCT_MAP_WCWC] = "WCWC",
    [CCT_MAP_CWCW] = "CWCW",
    [CCT_MAP_CCWW] = "CCWW",
    NULL //last
};

static setting_t mode_settings[] = {
    { .id = "OUT", //
      .label = "OUTPUT",
      .type = SETTING_TYPE_ONEOF,
      .oneof = { OUT_MODE_RGBW_CCT, OUT_MODE_RGBW_CCT, mode_labels } },
    {} //last element
};

static setting_t color_settings[] = {
    { .id = "RGBW_MAP",
      .label = "COLOR MAP",
      .type = SETTING_TYPE_ONEOF,
      .oneof = { RGBW_MAP_GBRW, RGBW_MAP_GBRW, rgbw_map_labels } },
    { .id = "COLOR",
      .label = "MANUAL COLOR",
      .type = SETTING_TYPE_COLOR,
      .color = {
          .val = { .r = 0xFF, .g = 0xFF, .b = 0xFF },
          .def = { .r = 0xFF, .g = 0xFF, .b = 0xFF },
      } },
    {} //last element
};

static setting_t cct_settings[] = {
    { .id = "CCT_MAP",
      .label = "CCT MAP",
      .type = SETTING_TYPE_ONEOF,
      .oneof = { CCT_MAP_CCWW, CCT_MAP_CCWW, cct_map_labels } },
    { .id = "CCT_VAL",
      .label = "MANUAL CCT",
      .type = SETTING_TYPE_NUM,
      .num = { 50, 50, { 0, 100 } } },
    {} //last element
};

static const settings_group_t board_settings[] = {
    { .id = MODE_SETTINGS_GR, .label = "MODE", .settings = mode_settings },
    { .id = COLOR_SETTINGS_GR, .label = "COLOR", .settings = color_settings },
    { .id = CCT_SETTINGS_GR, .label = "CCT", .settings = cct_settings },
    {}
};

static bsp_t brd_esp01_rgbw = { .id = "ESP-01_RGBW",
                                .ver = "1.0",
                                .settings_pack = board_settings };

bsp_t *const bsp = &brd_esp01_rgbw;

static i2c_dev_t        pca9632;
static rgbw_pca9632_t   lights[4];
static supla_channel_t *rgbw_channel;
static supla_channel_t *dimmer_channels[4];

static void button_cb(button_t *btn, button_state_t state)
{
    const uint8_t            brightness_steps[] = { 0, 25, 50, 75, 100 };
    static uint8_t           brightness_step = 0;
    TSD_SuplaChannelNewValue new_value = {};
    TRGBW_Value             *rgbw = (TRGBW_Value *)&new_value.value;
    EventBits_t              bits = device_get_event_bits();

    setting_t *output_mode = settings_pack_find(bsp->settings_pack, MODE_SETTINGS_GR, "OUT");
    setting_t *manual_color = settings_pack_find(bsp->settings_pack, COLOR_SETTINGS_GR, "COLOR");
    setting_t *manual_cct = settings_pack_find(bsp->settings_pack, CCT_SETTINGS_GR, "CCT_VAL");

    switch (state) {
    case BUTTON_CLICKED:
        ESP_LOGI(TAG, "btn clicked");
        switch (output_mode->oneof.val) {
        case OUT_MODE_RGBW_CCT:
            brightness_step++;
            rgbw->brightness = brightness_steps[brightness_step % sizeof(brightness_steps)];
            rgbw->colorBrightness = brightness_steps[brightness_step % sizeof(brightness_steps)];
            rgbw->R = manual_color ? manual_color->color.val.r : 0xFF;
            rgbw->G = manual_color ? manual_color->color.val.g : 0xFF;
            rgbw->B = manual_color ? manual_color->color.val.b : 0xFF;
            rgbw->whiteTemperature = manual_cct->num.val;

            rgbw_channel_set_value(rgbw_channel, &new_value);
            break;
        case OUT_MODE_4xDIMMER:
            brightness_step++;
            rgbw->brightness = brightness_steps[brightness_step % sizeof(brightness_steps)];
            for (int led = 0; led < 4; led++)
                rgbw_channel_set_value(dimmer_channels[led], &new_value);
            break;
        default:
            break;
        }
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
    button_init(&btn);

    ESP_ERROR_CHECK(i2cdev_init());
    ESP_ERROR_CHECK(rgbw_pca9632_device_init(&pca9632, I2C_NUM_0, GPIO_NUM_2, GPIO_NUM_3));
    return ESP_OK;
}

static void pulse_task(void *arg)
{
    setting_t *output_mode = settings_pack_find(bsp->settings_pack, MODE_SETTINGS_GR, "OUT");
    TSD_SuplaChannelNewValue new_value = {};
    TRGBW_Value             *rgbw = (TRGBW_Value *)&new_value.value;
    EventBits_t              bits;

    if (!output_mode) {
        ESP_LOGE(TAG, "output_mode setting not found");
        return;
    }

    while (1) {
        bits = device_get_event_bits();
        if (bits & DEVICE_CONFIG_EVENT_BIT) {
            rgbw->R = rgbw->R ? 0 : 255;
            rgbw->G = rgbw->G ? 0 : 255;
            rgbw->B = rgbw->B ? 0 : 255;
            rgbw->colorBrightness = rgbw->colorBrightness ? 0 : 100;
            rgbw->brightness = rgbw->brightness ? 0 : 100;
            rgbw->whiteTemperature = 50;

            switch (output_mode->oneof.val) {
            case OUT_MODE_RGBW_CCT:
                rgbw_channel_set_value(rgbw_channel, &new_value);
                break;
            case OUT_MODE_4xDIMMER:
                for (int led = 0; led < 4; led++)
                    rgbw_channel_set_value(dimmer_channels[led], &new_value);
                break;
            default:
                break;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
}

static void rgbw_identify_task(void *arg)
{
    setting_t               *output_mode = settings_pack_find(bsp->settings_pack, MODE_SETTINGS_GR,
                                                              "OUT");
    supla_channel_t         *channels[4] = {};
    TRGBW_Value              saved_values[4] = {};
    TSD_SuplaChannelNewValue new_value = {};
    TSD_SuplaChannelNewValue off_value = {};
    TRGBW_Value             *rgbw = (TRGBW_Value *)&new_value.value;
    int                      channel_count = 0;

    (void)arg;

    if (!output_mode) {
        ESP_LOGE(TAG, "output_mode setting not found");
        vTaskDelete(NULL);
        return;
    }

    switch (output_mode->oneof.val) {
    case OUT_MODE_RGBW_CCT:
        channels[channel_count++] = rgbw_channel;
        break;
    case OUT_MODE_4xDIMMER:
        for (int led = 0; led < 4; led++)
            channels[channel_count++] = dimmer_channels[led];
        break;
    default:
        ESP_LOGE(TAG, "unsupported output mode for identify");
        vTaskDelete(NULL);
        return;
    }

    for (int i = 0; i < channel_count; i++) {
        if (supla_channel_get_value(channels[i], &saved_values[i], sizeof(saved_values[i])) !=
            SUPLA_RESULT_TRUE) {
            ESP_LOGE(TAG, "failed to get channel value for identify");
            vTaskDelete(NULL);
            return;
        }
    }

    rgbw->brightness = 100;
    rgbw->colorBrightness = 100;
    rgbw->R = 0xFF;
    rgbw->G = 0xFF;
    rgbw->B = 0xFF;
    rgbw->whiteTemperature = 50;

    for (int i = 0; i < 2; i++) {
        for (int channel = 0; channel < channel_count; channel++) {
            if (rgbw_channel_set_value(channels[channel], &new_value) != SUPLA_RESULT_TRUE) {
                ESP_LOGE(TAG, "failed to turn on channel for identify");
                goto restore_values;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1000));

        for (int channel = 0; channel < channel_count; channel++) {
            if (rgbw_channel_set_value(channels[channel], &off_value) != SUPLA_RESULT_TRUE) {
                ESP_LOGE(TAG, "failed to turn off channel for identify");
                goto restore_values;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }

restore_values:
    for (int i = 0; i < channel_count; i++) {
        *rgbw = saved_values[i];
        if (rgbw_channel_set_value(channels[i], &new_value) != SUPLA_RESULT_TRUE)
            ESP_LOGE(TAG, "failed to restore channel value after identify");
    }
    vTaskDelete(NULL);
}

static int rgbw_on_identify_callback(supla_dev_t *dev)
{
    (void)dev;
    if (xTaskCreate(rgbw_identify_task, "identify", 2048, NULL, tskIDLE_PRIORITY, NULL) !=
        pdPASS) {
        ESP_LOGE(TAG, "failed to create identify task");
        return ESP_FAIL;
    }
    return 0;
}

esp_err_t board_supla_init(supla_dev_t *dev)
{
    setting_t *output_mode = settings_pack_find(bsp->settings_pack, MODE_SETTINGS_GR, "OUT");
    setting_t *rgbw_map = settings_pack_find(bsp->settings_pack, COLOR_SETTINGS_GR, "RGBW_MAP");
    setting_t *cct_map = settings_pack_find(bsp->settings_pack, CCT_SETTINGS_GR, "CCT_MAP");

    if (!output_mode) {
        ESP_LOGE(TAG, "output_mode setting not found");
        return ESP_FAIL;
    }

    switch (output_mode->oneof.val) {
    case OUT_MODE_RGBW_CCT: {
        ESP_ERROR_CHECK(rgbw_pca9632_init(&lights[0], &pca9632,
                                          rgbw_map ? rgbw_map->oneof.val : RGBW_MAP_GBRW,
                                          cct_map ? cct_map->oneof.val : CCT_MAP_CCWW));
        struct rgbw_channel_config rgbw_channel_conf = {
            .light = &lights[0].light,
            .supported_functions = SUPLA_RGBW_BIT_FUNC_DIMMER | SUPLA_RGBW_BIT_FUNC_RGB_LIGHTING |
                                   SUPLA_RGBW_BIT_FUNC_DIMMER_AND_RGB_LIGHTING |
                                   SUPLA_RGBW_BIT_FUNC_DIMMER_CCT,
            .default_function = SUPLA_CHANNELFNC_DIMMERANDRGBLIGHTING,
            .software_fade = true,
            .rgbw_commands = true,
        };

        rgbw_channel = rgbw_channel_create(&rgbw_channel_conf);
        if (!rgbw_channel) {
            ESP_LOGE(TAG, "failed to create RGBW channel");
            return ESP_FAIL;
        }
        supla_dev_add_channel(dev, rgbw_channel);
        ESP_LOGI(TAG, "RGBW/CCT channel created");
    } break;
    case OUT_MODE_4xDIMMER: {
        static const char *const captions[] = { "LED0", "LED1", "LED2", "LED3" };
        struct rgbw_channel_config dimmer_channel_conf = {
            .supported_functions = SUPLA_RGBW_BIT_FUNC_DIMMER,
            .default_function = SUPLA_CHANNELFNC_DIMMER,
            .software_fade = true,
        };

        for (int led = 0; led < 4; led++) {
            ESP_ERROR_CHECK(rgbw_pca9632_dimmer_init(&lights[led], &pca9632, led));
            dimmer_channel_conf.light = &lights[led].light;
            dimmer_channel_conf.caption = captions[led];
            dimmer_channels[led] = rgbw_channel_create(&dimmer_channel_conf);
            if (!dimmer_channels[led]) {
                ESP_LOGE(TAG, "failed to create dimmer %d", led);
                return ESP_FAIL;
            }
            supla_dev_add_channel(dev, dimmer_channels[led]);
        }
        ESP_LOGI(TAG, "4xDIMMER channel created");
    } break;
    default:
        break;
    }

    if (supla_dev_set_identify_callback(dev, rgbw_on_identify_callback) != SUPLA_RESULT_TRUE) {
        ESP_LOGE(TAG, "failed to set identify callback");
        return ESP_FAIL;
    }

    xTaskCreate(&pulse_task, "pulse", 2048, NULL, tskIDLE_PRIORITY, NULL);
    ESP_LOGI(TAG, "board init completed OK");
    return ESP_OK;
}

esp_err_t board_on_config_mode_init(void)
{
    TSD_SuplaChannelNewValue new_value = {};
    rgbw_channel_set_value(rgbw_channel, &new_value);
    return ESP_OK;
}

esp_err_t board_on_config_mode_exit(void)
{
    TSD_SuplaChannelNewValue new_value = {};
    rgbw_channel_set_value(rgbw_channel, &new_value);
    return ESP_OK;
}

#endif
