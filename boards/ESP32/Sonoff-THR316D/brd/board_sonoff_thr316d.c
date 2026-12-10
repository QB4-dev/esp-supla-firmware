#include <sdkconfig.h>
#include <math.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "freertos/event_groups.h"
#include <driver/gpio.h>

#include <board.h>
#include <button.h>
#include <status-led.h>
#include <led.h>
#include <generic-input.h>
#include <relay-channel.h>
#include <relay-gpio.h>
#include <remote-hvac-relay-channel.h>
#include <hvac-source-channel.h>
#include <hvac-thermostat-channel.h>
#include <thermometer-channel.h>
#include <thermometer-dht.h>
#include <tm1621.h>

#define LED_SETTINGS_GR "LED"
#define DRY_RELAY_SETTINGS_GR "DRY"
#define HVAC_RELAY_SETTINGS_GR "HVAC"
#define MAIN_RELAY_SETTINGS_GR "MAIN"
#define SENSOR_SETTINGS_GR "SENSOR"

static const char *TAG = "BSP";
static const char *led_state_labels[] = { [0] = "ON", [1] = "OFF", NULL };
static const char *dry_relay_mode_labels[] = {
    [0] = "RELAY",
    [1] = "REMOTE HVAC-SOURCE-RELAY",
    [2] = "LOCAL HVAC-SOURCE-RELAY",
    NULL,
};
static const char *main_relay_mode_labels[] = { [0] = "RELAY", [1] = "THERMOSTAT", NULL };
static const char *sensor_type_labels[] = { [0] = "NONE", [1] = "DHT22", NULL };

enum dry_relay_mode {
    DRY_RELAY_MODE_RELAY,
    DRY_RELAY_MODE_REMOTE_HVAC,
    DRY_RELAY_MODE_LOCAL_HVAC,
};

enum main_relay_mode {
    MAIN_RELAY_MODE_RELAY,
    MAIN_RELAY_MODE_THERMOSTAT,
};

enum sensor_type {
    SENSOR_TYPE_NONE,
    SENSOR_TYPE_DHT22,
};

static setting_t led_settings[] = {
    { .id = "ONLINE",
      .label = "ONLINE STATE",
      .type = SETTING_TYPE_ONEOF,
      .oneof = { 0, 0, led_state_labels } },
    {} //last element
};

static setting_t dry_relay_settings[] = {
    { .id = "MODE",
      .label = "DRY relay mode",
      .type = SETTING_TYPE_ONEOF,
      .oneof = { .val = DRY_RELAY_MODE_RELAY,
                 .def = DRY_RELAY_MODE_RELAY,
                 .options = dry_relay_mode_labels } },
    {} //last element
};

static setting_t main_relay_settings[] = {
    { .id = "MODE",
      .label = "Main relay mode",
      .type = SETTING_TYPE_ONEOF,
      .oneof = { .val = MAIN_RELAY_MODE_RELAY,
                 .def = MAIN_RELAY_MODE_RELAY,
                 .options = main_relay_mode_labels } },
    {} //last element
};

static setting_t sensor_settings[] = {
    { .id = "TYPE",
      .label = "Thermometer",
      .type = SETTING_TYPE_ONEOF,
      .oneof = { .val = SENSOR_TYPE_NONE, .def = SENSOR_TYPE_NONE, .options = sensor_type_labels } },
    {} //last element
};

static char      remote_hvac_shared_secret[65];
static setting_t remote_hvac_settings[] = {
    { .id = "ID",
      .label = "Remote HVAC group ID",
      .type = SETTING_TYPE_NUM,
      .num = { 1, 1, { 1, 2147483647 } } },
    { .id = "KEY",
      .label = "Remote HVAC shared key (16-64 bytes)",
      .type = SETTING_TYPE_TEXT,
      .text = { .val = remote_hvac_shared_secret,
                .def = "",
                .len = sizeof(remote_hvac_shared_secret) } },
    { .id = "TIMEOUT",
      .label = "Fail-off timeout (seconds)",
      .type = SETTING_TYPE_NUM,
      .num = { 10, 10, { 1, 3600 } } },
    { .id = "DELAY",
      .label = "Local HVAC source enable delay (seconds)",
      .type = SETTING_TYPE_NUM,
      .num = { 0, 0, { 0, 3600 } } },
    {} //last element
};

static const settings_group_t board_settings_pack[] = {
    { .id = LED_SETTINGS_GR, .label = "Led settings", .settings = led_settings },
    { .id = SENSOR_SETTINGS_GR, .label = "Sensor", .settings = sensor_settings },
    { .id = DRY_RELAY_SETTINGS_GR, .label = "Dry relay", .settings = dry_relay_settings },
    { .id = MAIN_RELAY_SETTINGS_GR, .label = "Main relay", .settings = main_relay_settings },
    { .id = HVAC_RELAY_SETTINGS_GR, .label = "Remote HVAC relay", .settings = remote_hvac_settings },
    {} //last element
};

static bsp_t brd_sonoff_thr316d = { .id = "SONOFF-THR316D",
                                    .ver = "1.0",
                                    .settings_pack = board_settings_pack };

bsp_t *const bsp = &brd_sonoff_thr316d;

static supla_status_led_t  *status_led;
static supla_channel_t     *sw_channel;
static supla_channel_t     *dry_relay_channel;
static supla_channel_t     *remote_hvac_relay_channel;
static supla_channel_t     *local_hvac_source_channel;
static supla_channel_t     *main_relay_channel;
static supla_channel_t     *main_thermostat_channel;
static supla_channel_t     *sensor_channel;
static volatile bool        config_mode_display;
static enum dry_relay_mode  dry_relay_mode;
static enum main_relay_mode main_relay_mode;
static bool                 dry_led_on;
static SemaphoreHandle_t    display_lock;
static thermometer_dht_t    dht_sensor;

const gpio_num_t sensor_power_gpio = GPIO_NUM_27;
const gpio_num_t sensor_input_gpio = GPIO_NUM_25;

static const struct tm1621_config display_config = {
    .data_gpio = GPIO_NUM_5,
    .cs_gpio = GPIO_NUM_17,
    .wr_gpio = GPIO_NUM_18,
    .rd_gpio = GPIO_NUM_23,
};
static tm1621_t display;

static const struct led_config auto_led_config = { .gpio = GPIO_NUM_13, .inv_logic = true };
static const struct led_config wifi_led_config = { .gpio = GPIO_NUM_15 };
static const struct led_config switch_led_config = { .gpio = GPIO_NUM_16, .inv_logic = true };

static led_t auto_led;
static led_t switch_led;
static led_t wifi_led;

relay_gpio_config_t dry_relay_conf = {
    .gpio_num = GPIO_NUM_4,
    .active_high = true,
};
static relay_t dry_relay;

relay_gpio_config_t main_relay_conf = {
    .gpio_num = GPIO_NUM_21,
    .active_high = true,
};
static relay_t main_relay;

static esp_err_t display_frame(const char *top, const char *bottom, bool top_is_number,
                               float top_value, uint32_t icons)
{
    if (!display)
        return ESP_OK;

    if (!display_lock || xSemaphoreTake(display_lock, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;

    esp_err_t err = top_is_number ? tm1621_set_number(display, TM1621_ROW_TOP, top_value) :
                                    tm1621_set_text(display, TM1621_ROW_TOP, top);
    if (err == ESP_OK)
        err = tm1621_set_text(display, TM1621_ROW_BOTTOM, bottom);
    if (err == ESP_OK)
        err = tm1621_set_icons(display, icons);
    xSemaphoreGive(display_lock);

    if (err != ESP_OK)
        ESP_LOGE(TAG, "Failed to update display: %s", esp_err_to_name(err));
    return err;
}

static esp_err_t display_status(const char *top, const char *bottom)
{
    return display_frame(top, bottom, false, 0.0f, TM1621_ICON_NONE);
}

static esp_err_t display_measurements(float temperature_c, float humidity)
{
    if (!display)
        return ESP_OK;

    if (!display_lock || xSemaphoreTake(display_lock, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;

    esp_err_t err = tm1621_set_number(display, TM1621_ROW_TOP, temperature_c);
    if (err == ESP_OK)
        err = tm1621_set_number(display, TM1621_ROW_BOTTOM, humidity);
    if (err == ESP_OK)
        err = tm1621_set_icons(display, TM1621_ICON_CELSIUS | TM1621_ICON_HUMIDITY);
    xSemaphoreGive(display_lock);

    if (err != ESP_OK)
        ESP_LOGE(TAG, "Failed to update thermometer display: %s", esp_err_to_name(err));
    return err;
}

static void dry_relay_led_set(bool is_on)
{
    if (dry_led_on == is_on)
        return;

    esp_err_t err = is_on ? led_set(switch_led, 500, 500) : LED_OFF(switch_led);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to update dry relay LED: %s", esp_err_to_name(err));
        return;
    }
    dry_led_on = is_on;
}

static void dry_relay_state_changed(void *context, bool is_on)
{
    (void)context;
    dry_relay_led_set(is_on);
}

static esp_err_t get_remote_hvac_relay_config(struct remote_hvac_relay_channel_config *config)
{
    setting_t *group_id_setting =
        settings_pack_find(bsp->settings_pack, HVAC_RELAY_SETTINGS_GR, "ID");
    setting_t *key_setting = settings_pack_find(bsp->settings_pack, HVAC_RELAY_SETTINGS_GR, "KEY");
    setting_t *timeout_setting =
        settings_pack_find(bsp->settings_pack, HVAC_RELAY_SETTINGS_GR, "TIMEOUT");
    size_t key_length = key_setting && key_setting->text.val ?
                            strnlen(key_setting->text.val, sizeof(remote_hvac_shared_secret)) :
                            0;

    if (!group_id_setting || group_id_setting->num.val <= 0 || !timeout_setting ||
        timeout_setting->num.val <= 0 || key_length < 16 || key_length > 64) {
        ESP_LOGE(TAG, "Remote HVAC relay requires a valid group ID, 16-64 byte key, and timeout");
        return ESP_ERR_INVALID_ARG;
    }

    *config = (struct remote_hvac_relay_channel_config){
        .relay = &dry_relay,
        .group_id = (uint32_t)group_id_setting->num.val,
        .shared_secret = key_setting->text.val,
        .fail_off_timeout_seconds = (uint32_t)timeout_setting->num.val,
        .on_state_changed = dry_relay_state_changed,
        .callback_context = NULL,
    };
    return ESP_OK;
}

static void display_render_screen(unsigned int screen)
{
    unsigned int screen_index = 0;

    if (sensor_channel) {
        if (screen == screen_index) {
            float     temperature_c = NAN;
            float     humidity = NAN;
            esp_err_t err =
                supla_thermometer_channel_get_local(sensor_channel, &temperature_c, &humidity);
            if (err != ESP_OK && err != ESP_ERR_INVALID_RESPONSE && err != ESP_ERR_INVALID_STATE)
                ESP_LOGE(TAG, "Failed to read thermometer display value: %s", esp_err_to_name(err));
            if (err == ESP_OK || err == ESP_ERR_INVALID_RESPONSE) {
                display_measurements(temperature_c, humidity);
            } else {
                display_frame("----", "----", false, 0.0f,
                              TM1621_ICON_CELSIUS | TM1621_ICON_HUMIDITY);
            }
            return;
        }
        screen_index++;
    }

    if (screen == screen_index) {
        if (main_thermostat_channel) {
            THVACValue value = {};
            if (supla_channel_get_value(main_thermostat_channel, &value, sizeof(value)) ==
                SUPLA_RESULT_TRUE) {
                display_frame(NULL, "SET", true, value.SetpointTemperatureHeat / 100.0f,
                              TM1621_ICON_CELSIUS);
            } else {
                display_frame("----", "SET", false, 0.0f, TM1621_ICON_CELSIUS);
            }
        } else {
            bool      is_on;
            esp_err_t err = relay_get_state(&main_relay, &is_on);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "Failed to read main relay display state: %s", esp_err_to_name(err));
                display_frame("REL", "----", false, 0.0f, TM1621_ICON_NONE);
            } else {
                display_frame("REL", is_on ? "ON" : "OFF", false, 0.0f, TM1621_ICON_NONE);
            }
        }
        return;
    }

    bool      is_on;
    esp_err_t err = relay_get_state(&dry_relay, &is_on);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read dry relay display state: %s", esp_err_to_name(err));
        display_frame(dry_relay_mode == DRY_RELAY_MODE_RELAY ? "DRY" : "HEAT", "----", false, 0.0f,
                      TM1621_ICON_NONE);
    } else {
        const char *label = dry_relay_mode == DRY_RELAY_MODE_RELAY ? "DRY" : "HEAT";
        display_frame(label, is_on ? "ON" : "OFF", false, 0.0f, TM1621_ICON_NONE);
    }
}

static unsigned int display_screen_count(void)
{
    return (sensor_channel ? 1U : 0U) + 2U;
}

static void display_carousel_task(void *arg)
{
    unsigned int screen = 0;
    unsigned int elapsed_ms = 0;

    (void)arg;
    for (;;) {
        bool is_on;
        if (relay_get_state(&dry_relay, &is_on) == ESP_OK)
            dry_relay_led_set(is_on);

        if (!config_mode_display && elapsed_ms == 0) {
            display_render_screen(screen);
            screen = (screen + 1) % display_screen_count();
        }

        vTaskDelay(pdMS_TO_TICKS(250));
        elapsed_ms += 250;
        if (elapsed_ms >= 3000)
            elapsed_ms = 0;
    }
}

static void switch_cb(gpio_num_t pin_num, input_event_t event, void *arg)
{
    TRelayChannel_Value relay_value = {};
    EventBits_t         bits = device_get_event_bits();

    const char *events[] = {
        [INPUT_EVENT_INIT] = "INPUT_EVENT_INIT",      [INPUT_EVENT_CLICK1] = "INPUT_EVENT_CLICKx1",
        [INPUT_EVENT_CLICK2] = "INPUT_EVENT_CLICKx2", [INPUT_EVENT_CLICK3] = "INPUT_EVENT_CLICKx3",
        [INPUT_EVENT_CLICK4] = "INPUT_EVENT_CLICKx4", [INPUT_EVENT_CLICK5] = "INPUT_EVENT_CLICKx5",
        [INPUT_EVENT_HOLD] = "INPUT_EVENT_HOLD",      [INPUT_EVENT_DONE] = "INPUT_EVENT_DONE"
    };

    ESP_LOGI(TAG, "input event GPIO %d: %s", pin_num, events[event]);
    switch (event) {
    case INPUT_EVENT_CLICK1:
        if (main_thermostat_channel) {
            THVACValue value = {};
            if (supla_channel_get_value(main_thermostat_channel, &value, sizeof(value)) !=
                SUPLA_RESULT_TRUE) {
                ESP_LOGE(TAG, "Failed to read main thermostat state for button toggle");
                break;
            }
            relay_value.hi = !value.IsOn;
            int rc =
                supla_thermostat_channel_set_enabled(main_thermostat_channel, relay_value.hi != 0);
            if (rc != ESP_OK) {
                ESP_LOGE(TAG, "Failed to toggle main thermostat: %s", esp_err_to_name(rc));
                break;
            }
        } else {
            if (!main_relay_channel)
                break;
            int current_state = supla_relay_channel_get_state(main_relay_channel);
            if (current_state < 0) {
                ESP_LOGE(TAG, "Failed to read main relay state for button toggle");
                break;
            }
            relay_value.hi = !current_state;
            int rc = supla_relay_channel_set_local(main_relay_channel, &relay_value);
            if (rc != ESP_OK) {
                ESP_LOGE(TAG, "Failed to toggle main relay: %s", esp_err_to_name(rc));
                break;
            }
        }
        if (dry_relay_channel) {
            int rc = supla_relay_channel_set_local(dry_relay_channel, &relay_value);
            if (rc != ESP_OK)
                ESP_LOGE(TAG, "Failed to toggle dry relay: %s", esp_err_to_name(rc));
        }
        break;
    case INPUT_EVENT_HOLD:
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
    remote_hvac_shared_secret[sizeof(remote_hvac_shared_secret) - 1] = '\0';

    setting_t *sensor_setting = settings_pack_find(bsp->settings_pack, SENSOR_SETTINGS_GR, "TYPE");
    bool       sensor_enabled = sensor_setting && sensor_setting->oneof.val == SENSOR_TYPE_DHT22;
    const gpio_config_t sensor_power_config = {
        .pin_bit_mask = 1ULL << sensor_power_gpio,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&sensor_power_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to configure thermometer power GPIO: %s", esp_err_to_name(err));
        return err;
    }
    err = gpio_set_level(sensor_power_gpio, sensor_enabled ? 1 : 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to set thermometer power GPIO: %s", esp_err_to_name(err));
        return err;
    }
    if (sensor_enabled)
        vTaskDelay(pdMS_TO_TICKS(2000));

    err = led_init(&auto_led, &auto_led_config);
    if (err != ESP_OK)
        return err;

    err = led_init(&switch_led, &switch_led_config);
    if (err != ESP_OK) {
        esp_err_t cleanup_err = led_delete(auto_led);
        if (cleanup_err != ESP_OK)
            ESP_LOGE(TAG, "Failed to clean up auto LED: %s", esp_err_to_name(cleanup_err));
        auto_led = NULL;
        return err;
    }

    err = LED_OFF(auto_led);
    if (err != ESP_OK)
        return err;
    err = LED_OFF(switch_led);
    if (err != ESP_OK)
        return err;

    err = tm1621_init(&display, &display_config);
    if (err == ESP_OK) {
        display_lock = xSemaphoreCreateMutex();
        if (!display_lock) {
            ESP_LOGE(TAG, "Failed to create display lock");
            tm1621_delete(display);
            display = NULL;
        } else {
            display_status("----", "----");
        }
    } else {
        ESP_LOGE(TAG, "Failed to initialize display: %s", esp_err_to_name(err));
    }

    err = relay_gpio_init(&dry_relay, &dry_relay_conf);
    if (err != ESP_OK)
        return err;
    err = relay_gpio_init(&main_relay, &main_relay_conf);
    if (err != ESP_OK) {
        relay_deinit(&dry_relay);
        return err;
    }

    return ESP_OK;
}

static esp_err_t add_sensor_channel(supla_dev_t *dev)
{
    setting_t *sensor_setting = settings_pack_find(bsp->settings_pack, SENSOR_SETTINGS_GR, "TYPE");
    int        sensor_type = sensor_setting ? sensor_setting->oneof.val : SENSOR_TYPE_NONE;

    if (sensor_type == SENSOR_TYPE_NONE)
        return ESP_OK;
    if (sensor_type != SENSOR_TYPE_DHT22) {
        ESP_LOGE(TAG, "Unsupported thermometer type %d", sensor_type);
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = thermometer_dht_init(&dht_sensor, DHT_TYPE_AM2301, sensor_input_gpio);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize DHT22: %s", esp_err_to_name(err));
        return err;
    }

    const struct thermometer_channel_config sensor_config = {
        .thermometer = &dht_sensor.thermometer,
        .poll_interval_ms = 2500,
        .include_humidity = true,
    };
    sensor_channel = supla_thermometer_channel_create(&sensor_config);
    if (!sensor_channel) {
        ESP_LOGE(TAG, "Failed to create DHT22 channel");
        thermometer_dht_deinit(&dht_sensor);
        return ESP_ERR_NO_MEM;
    }
    if (supla_dev_add_channel(dev, sensor_channel) != SUPLA_RESULT_TRUE) {
        ESP_LOGE(TAG, "Failed to add DHT22 channel to device");
        supla_thermometer_channel_delete(sensor_channel);
        sensor_channel = NULL;
        thermometer_dht_deinit(&dht_sensor);
        return ESP_FAIL;
    }

    return ESP_OK;
}

esp_err_t board_supla_init(supla_dev_t *dev)
{
    setting_t *led_setting = settings_pack_find(bsp->settings_pack, LED_SETTINGS_GR, "ONLINE");
    esp_err_t  err = led_init(&wifi_led, &wifi_led_config);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize Wi-Fi LED: %s", esp_err_to_name(err));
        return err;
    }

    struct status_led_config led_conf = {
        .led = wifi_led,
        .online_set = led_setting ? led_setting->boolean.val : false //
    };
    status_led = supla_status_led_init(dev, &led_conf);
    if (!status_led) {
        err = led_delete(wifi_led);
        if (err != ESP_OK)
            ESP_LOGE(TAG, "Failed to clean up Wi-Fi LED: %s", esp_err_to_name(err));
        wifi_led = NULL;
        return ESP_FAIL;
    }

    setting_t *dry_mode_setting =
        settings_pack_find(bsp->settings_pack, DRY_RELAY_SETTINGS_GR, "MODE");
    setting_t *main_mode_setting =
        settings_pack_find(bsp->settings_pack, MAIN_RELAY_SETTINGS_GR, "MODE");
    dry_relay_mode = dry_mode_setting ? dry_mode_setting->oneof.val : DRY_RELAY_MODE_RELAY;
    main_relay_mode = main_mode_setting ? main_mode_setting->oneof.val : MAIN_RELAY_MODE_RELAY;
    if (dry_relay_mode < DRY_RELAY_MODE_RELAY || dry_relay_mode > DRY_RELAY_MODE_LOCAL_HVAC ||
        main_relay_mode < MAIN_RELAY_MODE_RELAY || main_relay_mode > MAIN_RELAY_MODE_THERMOSTAT) {
        ESP_LOGE(TAG, "Invalid relay mode configuration");
        return ESP_ERR_INVALID_ARG;
    }

    err = add_sensor_channel(dev);
    if (err != ESP_OK)
        return err;

    if (dry_relay_mode == DRY_RELAY_MODE_RELAY) {
        const struct relay_channel_config dry_channel_config = {
            .relay = &dry_relay,
            .default_function = SUPLA_CHANNELFNC_POWERSWITCH,
            .supported_functions = RELAY_CH_SUPPORTED_FUNC_BITS,
            .on_state_changed = dry_relay_state_changed,
        };
        dry_relay_channel = supla_relay_channel_create(&dry_channel_config);
        if (!dry_relay_channel) {
            ESP_LOGE(TAG, "Failed to create dry relay channel");
            return ESP_ERR_NO_MEM;
        }
        supla_channel_set_default_caption(dry_relay_channel, "DRY");
        if (supla_dev_add_channel(dev, dry_relay_channel) != SUPLA_RESULT_TRUE) {
            ESP_LOGE(TAG, "Failed to add dry relay channel");
            supla_relay_channel_delete(dry_relay_channel);
            dry_relay_channel = NULL;
            return ESP_FAIL;
        }
    } else if (dry_relay_mode == DRY_RELAY_MODE_LOCAL_HVAC) {
        if (main_relay_mode != MAIN_RELAY_MODE_THERMOSTAT) {
            ESP_LOGE(TAG,
                     "Local HVAC-source relay requires the main relay to be in thermostat mode");
            return ESP_ERR_INVALID_STATE;
        }

        setting_t *delay_setting =
            settings_pack_find(bsp->settings_pack, HVAC_RELAY_SETTINGS_GR, "DELAY");
        const struct hvac_source_channel_config source_config = {
            .relay = &dry_relay,
            .enable_delay_seconds =
                delay_setting && delay_setting->num.val >= 0 ? (uint32_t)delay_setting->num.val : 0,
        };
        local_hvac_source_channel = hvac_source_channel_create(dev, &source_config);
        if (!local_hvac_source_channel) {
            ESP_LOGE(TAG, "Failed to create local HVAC-source channel");
            return ESP_FAIL;
        }
        supla_channel_set_default_caption(local_hvac_source_channel, "HEAT");
    } else if (dry_relay_mode == DRY_RELAY_MODE_REMOTE_HVAC) {
        struct remote_hvac_relay_channel_config remote_config;
        err = get_remote_hvac_relay_config(&remote_config);
        if (err != ESP_OK)
            return err;

        remote_hvac_relay_channel = remote_hvac_relay_channel_create(dev, &remote_config);
        if (!remote_hvac_relay_channel) {
            ESP_LOGE(TAG, "Failed to create remote HVAC relay channel");
            return ESP_FAIL;
        }
        supla_channel_set_default_caption(remote_hvac_relay_channel, "DRY");
    }

    if (main_relay_mode == MAIN_RELAY_MODE_THERMOSTAT) {
        const struct thermostat_channel_config thermostat_config = {
            .thermometer_channel = sensor_channel,
            .relay = &main_relay,
            .heat_or_cold_source_channel = local_hvac_source_channel,
            .controller_options = { .hysteresis_c = 0.5f },
            .setpoint_c = 22.0f,
            .poll_interval_ms = 1000,
        };
        main_thermostat_channel = supla_thermostat_channel_create(&thermostat_config);
        if (!main_thermostat_channel) {
            ESP_LOGE(TAG, "Failed to create main thermostat channel");
            return ESP_FAIL;
        }
        supla_channel_set_default_caption(main_thermostat_channel, "MAIN");
        if (supla_dev_add_channel(dev, main_thermostat_channel) != SUPLA_RESULT_TRUE) {
            ESP_LOGE(TAG, "Failed to add main thermostat channel");
            supla_thermostat_channel_delete(main_thermostat_channel);
            main_thermostat_channel = NULL;
            return ESP_FAIL;
        }
    } else {
        const struct relay_channel_config main_channel_config = {
            .relay = &main_relay,
            .default_function = SUPLA_CHANNELFNC_POWERSWITCH,
            .supported_functions = RELAY_CH_SUPPORTED_FUNC_BITS,
        };
        main_relay_channel = supla_relay_channel_create(&main_channel_config);
        if (!main_relay_channel) {
            ESP_LOGE(TAG, "Failed to create main relay channel");
            return ESP_ERR_NO_MEM;
        }
        supla_channel_set_default_caption(main_relay_channel, "MAIN");
        if (supla_dev_add_channel(dev, main_relay_channel) != SUPLA_RESULT_TRUE) {
            ESP_LOGE(TAG, "Failed to add main relay channel");
            supla_relay_channel_delete(main_relay_channel);
            main_relay_channel = NULL;
            return ESP_FAIL;
        }
    }

    if (local_hvac_source_channel) {
        err = hvac_source_channel_set_enabled(local_hvac_source_channel, true);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "Failed to enable local HVAC source: %s", esp_err_to_name(err));
            hvac_source_channel_set_enabled(local_hvac_source_channel, false);
            return err;
        }
    }

    const struct generic_input_config sw_conf = {
        .gpio = GPIO_NUM_0,
        .active_level = ACTIVE_LOW,
        .pull_mode = PULL_UP,
        .action_trigger_caps = SUPLA_ACTION_CAP_SHORT_PRESS_x1 | SUPLA_ACTION_CAP_SHORT_PRESS_x2 |
                               SUPLA_ACTION_CAP_SHORT_PRESS_x3 | SUPLA_ACTION_CAP_SHORT_PRESS_x4 |
                               SUPLA_ACTION_CAP_SHORT_PRESS_x5,
        .related_channel = main_thermostat_channel ? &main_thermostat_channel : &main_relay_channel,
        .on_event_cb = switch_cb,
    };
    sw_channel = supla_generic_input_create(&sw_conf);
    if (!sw_channel) {
        ESP_LOGE(TAG, "Failed to create switch input channel");
        return ESP_FAIL;
    }

    if (supla_dev_add_channel(dev, sw_channel) != SUPLA_RESULT_TRUE) {
        ESP_LOGE(TAG, "Failed to add switch input channel");
        return ESP_FAIL;
    }

    bool dry_state;
    err = relay_get_state(&dry_relay, &dry_state);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Failed to read initial dry relay state: %s", esp_err_to_name(err));
        return err;
    }
    dry_relay_led_set(dry_state);

    BaseType_t rc = xTaskCreate(display_carousel_task, "disp", 4096, NULL, tskIDLE_PRIORITY, NULL);
    if (rc != pdPASS) {
        ESP_LOGE(TAG, "Failed to create display carousel task");
        return ESP_ERR_NO_MEM;
    }

    return ESP_OK;
}

esp_err_t board_on_config_mode_init(void)
{
    config_mode_display = true;
    esp_err_t   err = ESP_OK;
    const char *device_id = device_get_id();

    if (remote_hvac_relay_channel)
        err = remote_hvac_relay_channel_set_enabled(remote_hvac_relay_channel, false);
    if (local_hvac_source_channel) {
        esp_err_t source_err = hvac_source_channel_set_enabled(local_hvac_source_channel, false);
        if (err == ESP_OK)
            err = source_err;
    }

    esp_err_t display_err = display_status("conf", device_id);
    return err != ESP_OK ? err : display_err;
}

esp_err_t board_on_config_mode_exit(void)
{
    esp_err_t err = ESP_OK;
    if (remote_hvac_relay_channel)
        err = remote_hvac_relay_channel_set_enabled(remote_hvac_relay_channel, true);
    if (err == ESP_OK && local_hvac_source_channel)
        err = hvac_source_channel_set_enabled(local_hvac_source_channel, true);
    if (err != ESP_OK)
        return err;

    config_mode_display = false;
    display_render_screen(0);
    return ESP_OK;
}
