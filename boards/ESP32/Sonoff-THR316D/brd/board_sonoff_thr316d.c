#include <sdkconfig.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "freertos/event_groups.h"

#include <board.h>
#include <button.h>
#include <status-led.h>
#include <led.h>
#include <generic-input.h>
#include <relay-channel.h>
#include <relay-gpio.h>
#include <remote-hvac-relay-channel.h>
#include <tm1621.h>

#define LED_SETTINGS_GR "LED"
#define DRY_RELAY_SETTINGS_GR "DRY"
#define HVAC_RELAY_SETTINGS_GR "HVAC"

static const char *TAG = "BSP";
static const char *led_state_labels[] = { [0] = "ON", [1] = "OFF", NULL };
static const char *dry_relay_mode_labels[] = { [0] = "RELAY", [1] = "REMOTE HVAC RELAY", NULL };

enum dry_relay_mode {
    DRY_RELAY_MODE_RELAY,
    DRY_RELAY_MODE_REMOTE_HVAC,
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
    {} //last element
};

static const settings_group_t board_settings_pack[] = {
    { .id = LED_SETTINGS_GR, .label = "Led settings", .settings = led_settings },
    { .id = DRY_RELAY_SETTINGS_GR, .label = "Dry relay", .settings = dry_relay_settings },
    { .id = HVAC_RELAY_SETTINGS_GR, .label = "Remote HVAC relay", .settings = remote_hvac_settings },
    {} //last element
};

static bsp_t brd_sonoff_thr316d = { .id = "SONOFF-THR316D",
                                    .ver = "1.0",
                                    .settings_pack = board_settings_pack };

bsp_t *const bsp = &brd_sonoff_thr316d;

static supla_status_led_t *status_led;
static supla_channel_t    *sw_channel;
static supla_channel_t    *dry_relay_channel;
static supla_channel_t    *remote_hvac_relay_channel;
static supla_channel_t    *main_relay_channel;
static bool                remote_hvac_mode;
static bool                config_mode_display;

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

const gpio_num_t sensor_power_gpio = GPIO_NUM_27;
const gpio_num_t sensor_input_gpio = GPIO_NUM_25;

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

static esp_err_t display_status(const char *top, const char *bottom)
{
    if (!display)
        return ESP_OK;

    esp_err_t err = tm1621_set_text(display, TM1621_ROW_TOP, top);
    if (err == ESP_OK)
        err = tm1621_set_text(display, TM1621_ROW_BOTTOM, bottom);
    if (err != ESP_OK)
        ESP_LOGE(TAG, "Failed to update display: %s", esp_err_to_name(err));
    return err;
}

static void main_relay_state_changed(void *context, bool is_on)
{
    led_t     led = context;
    esp_err_t err = is_on ? LED_ON(led) : LED_OFF(led);
    if (err != ESP_OK)
        ESP_LOGE(TAG, "Failed to update switch LED: %s", esp_err_to_name(err));

    if (!remote_hvac_mode && !config_mode_display)
        display_status("REL", is_on ? "ON" : "OFF");
}

static void display_heat_state(void *context, bool is_on)
{
    (void)context;
    if (config_mode_display)
        return;

    display_status("HEAT", is_on ? "ON" : "OFF");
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
        .on_state_changed = display_heat_state,
        .callback_context = display,
    };
    return ESP_OK;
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
        if (!main_relay_channel)
            break;

        relay_value.hi = !supla_relay_channel_get_state(main_relay_channel);
        supla_relay_channel_set_local(main_relay_channel, &relay_value);
        if (dry_relay_channel)
            supla_relay_channel_set_local(dry_relay_channel, &relay_value);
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

    esp_err_t err = led_init(&auto_led, &auto_led_config);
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
        tm1621_set_text(display, TM1621_ROW_TOP, "----");
        tm1621_set_text(display, TM1621_ROW_BOTTOM, "----");
    } else {
        ESP_LOGE(TAG, "Failed to initialize display: %s", esp_err_to_name(err));
    }

    relay_gpio_init(&dry_relay, &dry_relay_conf);
    relay_gpio_init(&main_relay, &main_relay_conf);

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

    struct generic_input_config sw_conf = {
        .gpio = GPIO_NUM_0,
        .active_level = ACTIVE_LOW,
        .pull_mode = PULL_UP,
        .action_trigger_caps = SUPLA_ACTION_CAP_SHORT_PRESS_x1 | SUPLA_ACTION_CAP_SHORT_PRESS_x2 |
                               SUPLA_ACTION_CAP_SHORT_PRESS_x3 | SUPLA_ACTION_CAP_SHORT_PRESS_x4 |
                               SUPLA_ACTION_CAP_SHORT_PRESS_x5,
        .related_channel = &main_relay_channel,
        .on_event_cb = switch_cb,
        .arg = main_relay_channel //
    };
    sw_channel = supla_generic_input_create(&sw_conf);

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
    remote_hvac_mode = dry_mode_setting &&
                       dry_mode_setting->oneof.val == DRY_RELAY_MODE_REMOTE_HVAC;
    if (remote_hvac_mode) {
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
        display_heat_state(display, false);
    } else {
        struct relay_channel_config dry_relay_channel_conf = {
            .relay = &dry_relay,
            .default_function = SUPLA_CHANNELFNC_POWERSWITCH,
            .supported_functions = RELAY_CH_SUPPORTED_FUNC_BITS
        };
        dry_relay_channel = supla_relay_channel_create(&dry_relay_channel_conf);
        if (!dry_relay_channel)
            return ESP_FAIL;
        supla_channel_set_default_caption(dry_relay_channel, "DRY");
        supla_dev_add_channel(dev, dry_relay_channel);
    }

    struct relay_channel_config relay_channel_conf = {
        .relay = &main_relay,
        .default_function = SUPLA_CHANNELFNC_POWERSWITCH,
        .supported_functions = RELAY_CH_SUPPORTED_FUNC_BITS,
        .on_state_changed = main_relay_state_changed,
        .callback_context = switch_led,
    };
    main_relay_channel = supla_relay_channel_create(&relay_channel_conf);
    if (!main_relay_channel)
        return ESP_FAIL;

    int main_relay_state = supla_relay_channel_get_state(main_relay_channel);
    if (main_relay_state < 0)
        return ESP_FAIL;
    main_relay_state_changed(switch_led, main_relay_state != 0);
    supla_channel_set_default_caption(main_relay_channel, "MAIN");

    supla_dev_add_channel(dev, main_relay_channel);
    supla_dev_add_channel(dev, sw_channel);
    return ESP_OK;
}

esp_err_t board_on_config_mode_init(void)
{
    config_mode_display = true;
    esp_err_t   err = ESP_OK;
    const char *device_id = device_get_id();

    if (remote_hvac_relay_channel)
        err = remote_hvac_relay_channel_set_enabled(remote_hvac_relay_channel, false);

    esp_err_t display_err = display_status("conf", device_id);
    return err != ESP_OK ? err : display_err;
}

esp_err_t board_on_config_mode_exit(void)
{
    esp_err_t err = ESP_OK;
    if (remote_hvac_relay_channel)
        err = remote_hvac_relay_channel_set_enabled(remote_hvac_relay_channel, true);
    if (err != ESP_OK)
        return err;

    config_mode_display = false;
    bool     is_on;
    relay_t *relay = remote_hvac_relay_channel ? &dry_relay : &main_relay;
    err = relay_get_state(relay, &is_on);
    if (err != ESP_OK)
        return err;

    return remote_hvac_relay_channel ? display_status("HEAT", is_on ? "ON" : "OFF") :
                                       display_status("REL", is_on ? "ON" : "OFF");
}
