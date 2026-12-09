#include <sdkconfig.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include "freertos/event_groups.h"

#include <board.h>
#include <button.h>
#include <status-led-rgb.h>
#include <relay-channel.h>
#include <libsupla/channel.h>

#include <thermometer-channel.h>
#include <thermometer-ds3231.h>
#include <thermometer-link.h>
#include <hvac-thermostat-channel.h>
#include <hvac-source-channel.h>
#include <remote-hvac-source-channel.h>
#include <relay-gpio.h>

static const char *TAG = "BSP";

#define LED_SETTINGS_GR "LED"
#define HVAC_SOURCE_SETTINGS_GR "HVAC"
#define RTC_SETTINGS_GR "RTC"
#define CHANNELS_COUNT 6

static const char *led_state_labels[] = { [0] = "ON", [1] = "OFF", NULL };
static setting_t   led_settings[] = { { .id = "ONLINE",
                                        .label = "ONLINE STATE",
                                        .type = SETTING_TYPE_ONEOF,
                                        .oneof = { 0, 0, led_state_labels } },
                                      {} };

static relay_t             board_relays[CHANNELS_COUNT];
static supla_channel_t    *board_relay_channels[CHANNELS_COUNT];
static supla_channel_t    *board_hvac_source_channel;
static bool                board_hvac_source_is_remote;
static relay_gpio_config_t board_relay_gpio_configs[CHANNELS_COUNT] = {
    { .gpio_num = GPIO_NUM_1, .active_high = true },
    { .gpio_num = GPIO_NUM_2, .active_high = true },
    { .gpio_num = GPIO_NUM_41, .active_high = true },
    { .gpio_num = GPIO_NUM_42, .active_high = true },
    { .gpio_num = GPIO_NUM_45, .active_high = true },
    { .gpio_num = GPIO_NUM_46, .active_high = true },
};

static i2c_dev_t            ds3231_rtc;
static thermometer_ds3231_t local_thermometer = { .i2c_dev = &ds3231_rtc };
static supla_channel_t     *local_temp_channel;
static char                 remote_hvac_source_shared_secret[65];
static setting_t            local_thermometer_settings[] = {
    { .id = "OFFSET",
                 .label = "Temperature offset",
                 .type = SETTING_TYPE_NUM,
                 .num = { 0, 0, { -20, 20 } } },
    {},
};

#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
static supla_channel_t *board_thermostat_channels[CHANNELS_COUNT];
static supla_channel_t *board_hvac_source_channels[CHANNELS_COUNT];
static size_t           board_hvac_source_channel_count;

#define THERMOMETERS_COUNT 6
#define THERMOMETER_SETTINGS_ID "TH"
#define CAPTION_SETTING_ID "CAPTION"
#define LINK_SETTING_ID "LINK"
#define MODE_SETTING_ID "MODE"
#define SOURCE_ENABLE_DELAY_SETTING_ID "ENABLE_DELAY"
#define DEFAULT_SOURCE_ENABLE_DELAY_SECONDS 10
#define MAX_SOURCE_ENABLE_DELAY_SECONDS 3600

enum channel_mode {
    CHANNEL_MODE_RELAY,
    CHANNEL_MODE_THERMOSTAT,
};

enum hvac_source_type {
    HVAC_SOURCE_TYPE_OFF,
    HVAC_SOURCE_TYPE_CHANNEL_1,
    HVAC_SOURCE_TYPE_CHANNEL_2,
    HVAC_SOURCE_TYPE_CHANNEL_3,
    HVAC_SOURCE_TYPE_CHANNEL_4,
    HVAC_SOURCE_TYPE_CHANNEL_5,
    HVAC_SOURCE_TYPE_CHANNEL_6,
    HVAC_SOURCE_TYPE_REMOTE,
};

static const char *channel_mode_options[] = {
    [CHANNEL_MODE_RELAY] = "RELAY",
    [CHANNEL_MODE_THERMOSTAT] = "THERMOSTAT",
    NULL,
};
static const char *hvac_source_type_options[] = {
    [HVAC_SOURCE_TYPE_OFF] = "OFF",
    [HVAC_SOURCE_TYPE_CHANNEL_1] = "Channel 1",
    [HVAC_SOURCE_TYPE_CHANNEL_2] = "Channel 2",
    [HVAC_SOURCE_TYPE_CHANNEL_3] = "Channel 3",
    [HVAC_SOURCE_TYPE_CHANNEL_4] = "Channel 4",
    [HVAC_SOURCE_TYPE_CHANNEL_5] = "Channel 5",
    [HVAC_SOURCE_TYPE_CHANNEL_6] = "Channel 6",
    [HVAC_SOURCE_TYPE_REMOTE] = "Remote",
    NULL,
};

static char               channel_labels[CHANNELS_COUNT][16];
static char               thermometer_links[CHANNELS_COUNT][256];
static supla_channel_t   *board_thermostat_channels[CHANNELS_COUNT];
static int                board_local_hvac_source_channel_index = -1;
static supla_channel_t   *board_link_thermometer_channels[CHANNELS_COUNT];
static thermometer_link_t link_thermometers[CHANNELS_COUNT];

#define DEFINE_CHANNEL_SETTINGS(index, number)                   \
    static setting_t channel_##number##_settings[] = {           \
        { .id = "LABEL",                                         \
          .label = "Label",                                      \
          .type = SETTING_TYPE_TEXT,                             \
          .text = { .val = channel_labels[index],                \
                    .def = "Channel " #number,                   \
                    .len = sizeof(channel_labels[index]) } },    \
        { .id = "MODE",                                          \
          .label = "Mode",                                       \
          .type = SETTING_TYPE_ONEOF,                            \
          .oneof = { .val = CHANNEL_MODE_RELAY,                  \
                     .def = CHANNEL_MODE_RELAY,                  \
                     .options = channel_mode_options } },        \
        { .id = "LINK",                                          \
          .label = "Thermometer link",                           \
          .type = SETTING_TYPE_TEXT,                             \
          .text = { .val = thermometer_links[index],             \
                    .def = "",                                   \
                    .len = sizeof(thermometer_links[index]) } }, \
        {}                                                       \
    }

DEFINE_CHANNEL_SETTINGS(0, 1);
DEFINE_CHANNEL_SETTINGS(1, 2);
DEFINE_CHANNEL_SETTINGS(2, 3);
DEFINE_CHANNEL_SETTINGS(3, 4);
DEFINE_CHANNEL_SETTINGS(4, 5);
DEFINE_CHANNEL_SETTINGS(5, 6);

#define CHANNEL_SETTINGS_GROUP(number) \
    { .id = "CH" #number, .label = "Channel " #number, .settings = channel_##number##_settings }

#else
enum hvac_source_type {
    HVAC_SOURCE_TYPE_OFF,
    HVAC_SOURCE_TYPE_REMOTE,
};

static const char *hvac_source_type_options[] = {
    [HVAC_SOURCE_TYPE_OFF] = "OFF",
    [HVAC_SOURCE_TYPE_REMOTE] = "Remote",
    NULL,
};
#endif

static setting_t hvac_source_settings[] = {
    { .id = "TYPE",
      .label = "Type",
      .type = SETTING_TYPE_ONEOF,
      .oneof = { .val = HVAC_SOURCE_TYPE_OFF,
                 .def = HVAC_SOURCE_TYPE_OFF,
                 .options = hvac_source_type_options } },
    { .id = "ID",
      .label = "Remote Group ID",
      .type = SETTING_TYPE_NUM,
      .num = { 1, 1, { 1, 2147483647 } } },
    { .id = "KEY",
      .label = "Remote key (16-64 bytes)",
      .type = SETTING_TYPE_TEXT,
      .text = { .val = remote_hvac_source_shared_secret,
                .def = "",
                .len = sizeof(remote_hvac_source_shared_secret) } },
    {
        .id = "DELAY",
        .label = "Enable delay (seconds)",
        .type = SETTING_TYPE_NUM,
        .num = { 10, 10, { 0, 3600 } },
    },
    {},
};

static esp_err_t remote_hvac_source_settings_get(uint32_t *group_id, const char **secret)
{
    setting_t *group_id_setting =
        settings_pack_find(bsp->settings_pack, HVAC_SOURCE_SETTINGS_GR, "ID");
    setting_t *secret_setting =
        settings_pack_find(bsp->settings_pack, HVAC_SOURCE_SETTINGS_GR, "KEY");
    if (!group_id_setting || !secret_setting || group_id_setting->num.val <= 0 ||
        !secret_setting->text.val || !secret_setting->text.val[0]) {
        ESP_LOGE(TAG, "Remote HVAC source requires a valid group ID and shared key");
        return ESP_ERR_INVALID_ARG;
    }

    size_t secret_length =
        strnlen(secret_setting->text.val, sizeof(remote_hvac_source_shared_secret));
    if (secret_length < 16 || secret_length > 64) {
        ESP_LOGE(TAG, "Remote HVAC source shared key must be 16-64 bytes (got %u)",
                 (unsigned)secret_length);
        return ESP_ERR_INVALID_ARG;
    }

    *group_id = (uint32_t)group_id_setting->num.val;
    *secret = secret_setting->text.val;
    return ESP_OK;
}

#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
static const settings_group_t board_settings_pack[] = {
    { .id = LED_SETTINGS_GR, .label = "Led settings", .settings = led_settings },
    { .id = RTC_SETTINGS_GR, .label = "RTC thermometer", .settings = local_thermometer_settings },
    { .id = HVAC_SOURCE_SETTINGS_GR, .label = "HVAC source", .settings = hvac_source_settings },
    CHANNEL_SETTINGS_GROUP(1),
    CHANNEL_SETTINGS_GROUP(2),
    CHANNEL_SETTINGS_GROUP(3),
    CHANNEL_SETTINGS_GROUP(4),
    CHANNEL_SETTINGS_GROUP(5),
    CHANNEL_SETTINGS_GROUP(6),
    {},
};

static const char *const channel_group_ids[CHANNELS_COUNT] = { "CH1", "CH2", "CH3",
                                                               "CH4", "CH5", "CH6" };

static setting_t *channel_setting(int channel_index, const char *setting_id)
{
    return settings_pack_find(bsp->settings_pack, channel_group_ids[channel_index], setting_id);
}

static bool channel_uses_thermostat(int channel_index)
{
    setting_t *mode = channel_setting(channel_index, "MODE");
    return mode && mode->oneof.val == CHANNEL_MODE_THERMOSTAT;
}

static int configured_hvac_source_channel(int source_type)
{
    if (source_type < HVAC_SOURCE_TYPE_CHANNEL_1 || source_type > HVAC_SOURCE_TYPE_CHANNEL_6)
        return -1;
    return source_type - HVAC_SOURCE_TYPE_CHANNEL_1;
}

static const char *channel_label(int channel_index)
{
    setting_t *label = channel_setting(channel_index, "LABEL");
    if (label && label->text.val && label->text.val[0])
        return label->text.val;

    static const char *const default_labels[CHANNELS_COUNT] = {
        "Channel 1", "Channel 2", "Channel 3", "Channel 4", "Channel 5", "Channel 6",
    };
    return default_labels[channel_index];
}

static setting_t *thermometer_setting(int thermometer_index, const char *setting_id)
{
    return channel_setting(thermometer_index, setting_id);
}

#else
static const settings_group_t board_settings_pack[] = {
    { .id = LED_SETTINGS_GR, .label = "Led settings", .settings = led_settings },
    { .id = RTC_SETTINGS_GR, .label = "RTC thermometer", .settings = local_thermometer_settings },
    { .id = HVAC_SOURCE_SETTINGS_GR, .label = "HVAC source", .settings = hvac_source_settings },
    {},
};
#endif

static int configured_hvac_source_type(void)
{
    setting_t *setting = settings_pack_find(bsp->settings_pack, HVAC_SOURCE_SETTINGS_GR, "TYPE");
    return setting ? setting->oneof.val : HVAC_SOURCE_TYPE_OFF;
}

static bsp_t brd_esp32s3_relay_6ch = {
    .id = "ESP32-S3-RELAY-6CH",
    .ver = "1.0",
    .settings_pack = board_settings_pack,
};

bsp_t *const bsp = &brd_esp32s3_relay_6ch;

static supla_status_led_rgb_t status_led;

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

static esp_err_t add_local_thermometer(supla_dev_t *dev)
{
    setting_t *offset_setting = settings_pack_find(bsp->settings_pack, RTC_SETTINGS_GR, "OFFSET");
    if (!offset_setting || offset_setting->num.val < -20 || offset_setting->num.val > 20) {
        ESP_LOGE(TAG, "Invalid local RTC thermometer offset setting");
        return ESP_ERR_INVALID_ARG;
    }
    local_thermometer.temp_offset = (int8_t)offset_setting->num.val;

    esp_err_t err = thermometer_ds3231_init(&local_thermometer);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize local DS3231 thermometer: %s", esp_err_to_name(err));
        return err;
    }

    const struct thermometer_channel_config local_thermometer_config = {
        .thermometer = &local_thermometer.thermometer,
        .default_caption = "RTC",
    };
    local_temp_channel = supla_thermometer_channel_create(&local_thermometer_config);
    if (!local_temp_channel) {
        ESP_LOGE(TAG, "Failed to create local thermometer channel");
        thermometer_ds3231_deinit(&local_thermometer);
        return ESP_ERR_NO_MEM;
    }
    if (supla_dev_add_channel(dev, local_temp_channel) != SUPLA_RESULT_TRUE) {
        ESP_LOGE(TAG, "Failed to add local thermometer channel");
        supla_thermometer_channel_delete(local_temp_channel);
        local_temp_channel = NULL;
        thermometer_ds3231_deinit(&local_thermometer);
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Initialized local DS3231 RTC thermometer");
    return ESP_OK;
}

#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
static esp_err_t add_link_thermometers(supla_dev_t *dev)
{
    static const char *const captions[CHANNELS_COUNT] = {
        "Link 1", "Link 2", "Link 3", "Link 4", "Link 5", "Link 6",
    };

    for (int i = 0; i < CHANNELS_COUNT; i++) {
        setting_t *link_setting = thermometer_setting(i, "LINK");
        if (!link_setting || !link_setting->text.val || !link_setting->text.val[0])
            continue;

        const struct thermometer_link_config link_config = {
            .url = link_setting->text.val,
            .fallback_thermometer = &local_thermometer.thermometer,
            .poll_interval_ms = 10000,
            .retries = 10,
        };
        esp_err_t err = thermometer_link_init(&link_thermometers[i], &link_config);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to initialize linked thermometer %d: %s", i + 1,
                     esp_err_to_name(err));
            return err;
        }

        const struct thermometer_channel_config channel_config = {
            .thermometer = &link_thermometers[i].thermometer,
            .default_caption = captions[i],
            .poll_interval_ms = 10000,
        };
        supla_channel_t *channel = supla_thermometer_channel_create(&channel_config);
        if (!channel) {
            ESP_LOGE(TAG, "Failed to create linked thermometer channel %d", i + 1);
            thermometer_link_deinit(&link_thermometers[i]);
            return ESP_ERR_NO_MEM;
        }
        if (supla_dev_add_channel(dev, channel) != SUPLA_RESULT_TRUE) {
            ESP_LOGE(TAG, "Failed to add linked thermometer channel %d", i + 1);
            supla_thermometer_channel_delete(channel);
            thermometer_link_deinit(&link_thermometers[i]);
            return ESP_FAIL;
        }
        board_link_thermometer_channels[i] = channel;
    }

    return ESP_OK;
}
#endif

static esp_err_t board_rtc_init(i2c_dev_t *i2c_rtc)
{
    esp_err_t err;
    struct tm tm;

    ESP_ERROR_CHECK(i2cdev_init());

    /* Enable I2C pull-ups */
    i2c_rtc->cfg.scl_pullup_en = true;
    i2c_rtc->cfg.sda_pullup_en = true;

    err = ds3231_init_desc(i2c_rtc, I2C_NUM_0, GPIO_NUM_4, GPIO_NUM_5);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Failed to initialize  DS3231 RTC: %s", esp_err_to_name(err));
        return err;
    }

    err = ds3231_get_time(i2c_rtc, &tm);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to get RTC time: %s", esp_err_to_name(err));
        return err;
    }
    ESP_LOGI(TAG, "RTC time: %04d-%02d-%02d %02d:%02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1,
             tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return ESP_OK;
}

esp_err_t board_early_init(void)
{
    esp_err_t rc;
    ESP_ERROR_CHECK_WITHOUT_ABORT(board_rtc_init(&ds3231_rtc));

    ESP_ERROR_CHECK(button_init(&btn));
    settings_nvs_read(bsp->settings_pack);
    remote_hvac_source_shared_secret[sizeof(remote_hvac_source_shared_secret) - 1] = '\0';
    settings_pack_print(bsp->settings_pack);

    for (int i = 0; i < CHANNELS_COUNT; i++) {
        rc = relay_gpio_init(&board_relays[i], &board_relay_gpio_configs[i]);
        if (rc != ESP_OK) {
            while (i > 0) {
                i--;
                relay_deinit(&board_relays[i]);
            }
            return rc;
        }
    }
#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
    for (int i = 0; i < CHANNELS_COUNT; i++) {
        channel_labels[i][sizeof(channel_labels[i]) - 1] = '\0';
        thermometer_links[i][sizeof(thermometer_links[i]) - 1] = '\0';
    }
#endif

    return ESP_OK;
}

static int supla_server_rtc_sync(supla_dev_t *dev, TSDC_UserLocalTimeResult *lt)
{
    struct tm tm;

    tm.tm_year = lt->year - 1900;
    tm.tm_mon = lt->month - 1;
    tm.tm_mday = lt->day;

    tm.tm_hour = lt->hour;
    tm.tm_min = lt->min;
    tm.tm_sec = lt->sec;
    tm.tm_isdst = -1; //use timezone data to determine if DST is used

    esp_err_t err = ds3231_set_time(&ds3231_rtc, &tm);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set RTC time: %s", esp_err_to_name(err));
    }
    return supla_esp_server_time_sync(dev, lt);
}

esp_err_t board_supla_init(supla_dev_t *dev)
{
    supla_dev_set_server_time_sync_callback(dev, supla_server_rtc_sync);

    setting_t *led_setting = settings_pack_find(bsp->settings_pack, LED_SETTINGS_GR, "ONLINE");
#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
    supla_channel_t *default_hvac_source_channel = NULL;
#endif
    int                          source_type = configured_hvac_source_type();
    struct status_led_rgb_config led_conf = {
        .gpio = GPIO_NUM_38,
        .type = LED_MODEL_WS2812,
        .pixel_format = LED_STRIP_COLOR_COMPONENT_FMT_RGB,
        .color = { .g = 0xff },
        .online_set = led_setting ? led_setting->boolean.val : false,
    };

    status_led = supla_status_led_rgb_init(dev, &led_conf);
    if (!status_led)
        return ESP_FAIL;

    esp_err_t err = add_local_thermometer(dev);
    if (err != ESP_OK)
        return err;

#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
    err = add_link_thermometers(dev);
    if (err != ESP_OK)
        return err;
#endif

    switch (source_type) {
    case HVAC_SOURCE_TYPE_OFF:
        break;
#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
    case HVAC_SOURCE_TYPE_CHANNEL_1:
    case HVAC_SOURCE_TYPE_CHANNEL_2:
    case HVAC_SOURCE_TYPE_CHANNEL_3:
    case HVAC_SOURCE_TYPE_CHANNEL_4:
    case HVAC_SOURCE_TYPE_CHANNEL_5:
    case HVAC_SOURCE_TYPE_CHANNEL_6: {
        int source_index = configured_hvac_source_channel(source_type);
        if (source_index < 0) {
            ESP_LOGW(TAG, "Local HVAC source channel setting is invalid; skipping source");
            break;
        }

        setting_t *enable_delay_setting =
            settings_pack_find(bsp->settings_pack, HVAC_SOURCE_SETTINGS_GR, "DELAY");
        const struct hvac_source_channel_config source_config = {
            .relay = &board_relays[source_index],
            .poll_interval_ms = 250,
            .enable_delay_seconds = enable_delay_setting && enable_delay_setting->num.val >= 0 ?
                                        (uint32_t)enable_delay_setting->num.val :
                                        10,
        };
        supla_channel_t *source = hvac_source_channel_create(dev, &source_config);
        if (!source) {
            ESP_LOGE(TAG, "Failed to initialize HVAC source channel %d", source_index + 1);
            return ESP_FAIL;
        }
        if (supla_channel_set_default_caption(source, channel_label(source_index)) !=
            SUPLA_RESULT_TRUE) {
            ESP_LOGE(TAG, "Failed to set HVAC source channel %d label", source_index + 1);
            hvac_source_channel_delete(source);
            return ESP_FAIL;
        }

        board_hvac_source_channel = source;
        board_local_hvac_source_channel_index = source_index;
        default_hvac_source_channel = source;
        ESP_LOGI(TAG, "Registered channel %d as local HVAC source", source_index + 1);
        break;
    }
#endif
    case HVAC_SOURCE_TYPE_REMOTE: {
        uint32_t    group_id;
        const char *secret;
        err = remote_hvac_source_settings_get(&group_id, &secret);
        if (err != ESP_OK) {
            ESP_LOGW(TAG,
                     "Skipping optional remote HVAC source channel because settings are invalid");
            break;
        }

        setting_t *enable_delay_setting =
            settings_pack_find(bsp->settings_pack, HVAC_SOURCE_SETTINGS_GR, "DELAY");
        const struct remote_hvac_source_channel_config source_config = {
            .poll_interval_ms = 250,
            .enable_delay_seconds = enable_delay_setting && enable_delay_setting->num.val >= 0 ?
                                        (uint32_t)enable_delay_setting->num.val :
                                        10,
            .group_id = group_id,
            .shared_secret = secret,
            .heartbeat_interval_ms = 2000,
        };
        board_hvac_source_channel = remote_hvac_source_channel_create(dev, &source_config);
        if (!board_hvac_source_channel) {
            ESP_LOGE(TAG,
                     "Failed to create optional remote HVAC source channel; continuing without it");
            break;
        }
        board_hvac_source_is_remote = true;
#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
        default_hvac_source_channel = board_hvac_source_channel;
#endif
        break;
    }
    default:
        ESP_LOGW(TAG, "Unknown HVAC source type %d; skipping source", source_type);
        break;
    }

    const struct relay_channel_config relay_channel_conf = {
        .default_function = SUPLA_CHANNELFNC_POWERSWITCH,
        .supported_functions = RELAY_CH_SUPPORTED_FUNC_BITS,
    };

    for (int i = 0; i < CHANNELS_COUNT; i++) {
#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
        if (i == board_local_hvac_source_channel_index)
            continue;

        if (channel_uses_thermostat(i)) {
            struct thermostat_channel_config thermostat_conf = {
                .relay = &board_relays[i],
                .thermometer_channel = board_link_thermometer_channels[i] ?
                                           board_link_thermometer_channels[i] :
                                           local_temp_channel,
                .heat_or_cold_source_channel = default_hvac_source_channel,
                .aux_thermometer_type = SUPLA_HVAC_AUX_THERMOMETER_TYPE_NOT_SET,
                .setpoint_c = 22.0f,
                .controller_options = { .hysteresis_c = 0.5f },
                .poll_interval_ms = 1000,
            };
            supla_channel_t *thermostat_channel = supla_thermostat_channel_create(&thermostat_conf);
            if (!thermostat_channel) {
                ESP_LOGE(TAG, "Failed to create thermostat channel %d", i + 1);
                return ESP_ERR_NO_MEM;
            }
            if (supla_channel_set_default_caption(thermostat_channel, channel_label(i)) !=
                SUPLA_RESULT_TRUE) {
                ESP_LOGE(TAG, "Failed to set thermostat channel %d label", i + 1);
                supla_thermostat_channel_delete(thermostat_channel);
                return ESP_FAIL;
            }
            if (supla_dev_add_channel(dev, thermostat_channel) != SUPLA_RESULT_TRUE) {
                ESP_LOGE(TAG, "Failed to add thermostat channel %d", i + 1);
                supla_thermostat_channel_delete(thermostat_channel);
                return ESP_FAIL;
            }
            board_thermostat_channels[i] = thermostat_channel;
            continue;
        }
        if (channel_uses_heat_output(i))
            continue;
#endif
        struct relay_channel_config channel_conf = relay_channel_conf;
        channel_conf.relay = &board_relays[i];

        supla_channel_t *relay_channel = supla_relay_channel_create(&channel_conf);
        if (!relay_channel) {
            ESP_LOGE(TAG, "Failed to create relay channel %d", i + 1);
            return ESP_ERR_NO_MEM;
        }
#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
        if (supla_channel_set_default_caption(relay_channel, channel_label(i)) !=
            SUPLA_RESULT_TRUE) {
            ESP_LOGE(TAG, "Failed to set relay channel %d label", i + 1);
            supla_relay_channel_delete(relay_channel);
            return ESP_FAIL;
        }
#endif
        if (supla_dev_add_channel(dev, relay_channel) != SUPLA_RESULT_TRUE) {
            ESP_LOGE(TAG, "Failed to add relay channel %d", i + 1);
            supla_relay_channel_delete(relay_channel);
            return ESP_FAIL;
        }
        board_relay_channels[i] = relay_channel;
    }

#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
    if (board_hvac_source_channel && !board_hvac_source_is_remote) {
        err = hvac_source_channel_set_enabled(board_hvac_source_channel, true);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to enable HVAC source channel: %s", esp_err_to_name(err));
            esp_err_t disable_err =
                hvac_source_channel_set_enabled(board_hvac_source_channel, false);
            if (disable_err != ESP_OK)
                ESP_LOGE(TAG, "Failed to disable HVAC source channel: %s",
                         esp_err_to_name(disable_err));
            return err;
        }
    }
#endif

    if (board_hvac_source_channel && board_hvac_source_is_remote) {
        err = remote_hvac_source_channel_set_enabled(board_hvac_source_channel, true);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to enable remote HVAC source: %s", esp_err_to_name(err));
            remote_hvac_source_channel_set_enabled(board_hvac_source_channel, false);
            return err;
        }
    }

    ESP_LOGI(TAG, "board init completed OK");
    return ESP_OK;
}

esp_err_t board_on_config_mode_init(void)
{
    esp_err_t result = ESP_OK;

    for (int i = 0; i < CHANNELS_COUNT; i++) {
        esp_err_t rc;
#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
        /* Disable thermostat channel if it exists */
        if (board_thermostat_channels[i]) {
            rc = supla_thermostat_channel_set_enabled(board_thermostat_channels[i], false);
            if (rc != ESP_OK)
                ESP_LOGE(TAG, "Failed to disable thermostat channel %d: %s", i + 1,
                         esp_err_to_name(rc));
        } else if (i == board_local_hvac_source_channel_index) {
            rc = ESP_OK;
        } else
#endif
        /* Disable relay channel if it exists */
        {
            TRelayChannel_Value relay_value = {};
            if (board_relay_channels[i])
                rc = supla_relay_channel_set_local(board_relay_channels[i], &relay_value);
            else
                rc = ESP_ERR_INVALID_STATE;
            if (rc != ESP_OK)
                ESP_LOGE(TAG, "Failed to disable relay channel %d: %s", i + 1, esp_err_to_name(rc));
        }

        /* Force the relay output off regardless of the channel state */
        esp_err_t relay_rc = relay_off(&board_relays[i]);
        if (relay_rc != ESP_OK)
            ESP_LOGE(TAG, "Failed to force output %d off: %s", i + 1, esp_err_to_name(relay_rc));

        if (result == ESP_OK && rc != ESP_OK)
            result = rc;
        if (result == ESP_OK && relay_rc != ESP_OK)
            result = relay_rc;
    }

#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
    if (board_hvac_source_channel && !board_hvac_source_is_remote) {
        esp_err_t rc = hvac_source_channel_set_enabled(board_hvac_source_channel, false);
        if (rc != ESP_OK) {
            ESP_LOGE(TAG, "Failed to disable HVAC source channel: %s", esp_err_to_name(rc));
            if (result == ESP_OK)
                result = rc;
        }
    }
#endif

    if (board_hvac_source_channel && board_hvac_source_is_remote) {
        esp_err_t rc = remote_hvac_source_channel_set_enabled(board_hvac_source_channel, false);
        if (rc != ESP_OK) {
            ESP_LOGE(TAG, "Failed to disable remote HVAC source: %s", esp_err_to_name(rc));
            if (result == ESP_OK)
                result = rc;
        }
    }

    return result;
}

esp_err_t board_on_config_mode_exit(void)
{
    esp_err_t result = ESP_OK;

#ifdef CONFIG_BSP_RELAY_6CH_ENABLE_HVAC
    if (board_hvac_source_channel && !board_hvac_source_is_remote) {
        esp_err_t rc = hvac_source_channel_set_enabled(board_hvac_source_channel, true);
        if (rc != ESP_OK) {
            ESP_LOGE(TAG, "Failed to enable HVAC source channel: %s", esp_err_to_name(rc));
            if (result == ESP_OK)
                result = rc;
        }
    }

#endif

    if (board_hvac_source_channel && board_hvac_source_is_remote) {
        esp_err_t rc = remote_hvac_source_channel_set_enabled(board_hvac_source_channel, true);
        if (rc != ESP_OK) {
            ESP_LOGE(TAG, "Failed to enable remote HVAC source: %s", esp_err_to_name(rc));
            if (result == ESP_OK)
                result = rc;
        }
    }
    return result;
}
