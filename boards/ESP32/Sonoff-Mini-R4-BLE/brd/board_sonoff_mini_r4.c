#include <sdkconfig.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "freertos/event_groups.h"

#include <board.h>
#include <button.h>
#include <status-led.h>
#include <led.h>
#include <generic-input.h>
#include <input-gpio.h>
#include <cct-lampsmart-ble.h>
#include <rgbw-channel.h>
#include <relay-gpio.h>
#ifdef CONFIG_BSP_SONOFF_MINI_R4

#define LED_SETTINGS_GR "LED"
#define BLE_SETTINGS_GR "BLE"

static const char *TAG = "BSP";
static const char *led_state_labels[] = { [0] = "ON", [1] = "OFF", NULL };

static const char *protocol_labels[] = { [CCT_LAMPSMART_V3] = "V3",
                                         [CCT_LAMPSMART_V2] = "V2",
                                         [CCT_LAMPSMART_V1A] = "V1A",
                                         [CCT_LAMPSMART_V1B] = "V1B",
                                         NULL };

static setting_t led_settings[] = {
    { .id = "ONLINE",
      .label = "ONLINE STATE",
      .type = SETTING_TYPE_ONEOF,
      .oneof = { 0, 0, led_state_labels } },
    {} //last element
};

static setting_t ble_settings[] = {
    { .id = "PROTO",
      .label = "PROTOCOL",
      .type = SETTING_TYPE_ONEOF,
      .oneof = { 0, 0, protocol_labels } },
    { .id = "GROUP_ID",
      .label = "GROUP ID",
      .type = SETTING_TYPE_NUM,
      .num = { 0, 0, { 1, 0xFFFF } } },
    {} //last element
};

static const settings_group_t board_settings_pack[] = {
    { .id = LED_SETTINGS_GR, .label = "Led settings", .settings = led_settings },
    { .id = BLE_SETTINGS_GR, .label = "LampSmart BLE settings", .settings = ble_settings },
    {} //last element
};

static bsp_t brd_sonoff_mini_r4 = { .id = "SONOFF-MINI-R4-BLE",
                                    .ver = "1.0",
                                    .settings_pack = board_settings_pack };

bsp_t *const bsp = &brd_sonoff_mini_r4;

static supla_status_led_t *status_led;
static led_t               status_indicator_led;
static supla_channel_t    *sw_channel;
static supla_channel_t    *ble_channel;
static cct_lampsmart_t     lamp;

static esp_err_t settings_handler(const settings_group_t *settings, void *arg)
{
    cct_lampsmart_variant_t variant;
    uint32_t                group_id;

    setting_t *proto_set = settings_pack_find(bsp->settings_pack, BLE_SETTINGS_GR, "PROTO");
    setting_t *group_set = settings_pack_find(bsp->settings_pack, BLE_SETTINGS_GR, "GROUP_ID");

    variant = proto_set ? proto_set->oneof.val : CCT_LAMPSMART_V3;
    group_id = group_set ? group_set->num.val : 0x1234;

    esp_err_t err = cct_lampsmart_configure(arg, variant, group_id);
    if (err != ESP_OK)
        return err;

    ESP_LOGI(TAG, "Settings updated: pairing protocol=%s group_id=0x%08" PRIX32,
             protocol_labels[variant], group_id);

    return cct_lampsmart_pair(arg);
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

static void switch_cb(uint8_t pin_num, input_event_t event, void *arg)
{
    TSD_SuplaChannelNewValue new_value = {};
    TRGBW_Value             *rgbw = (TRGBW_Value *)&new_value.value;

    const char *events[] = {
        [INPUT_EVENT_INIT] = "INPUT_EVENT_INIT",      [INPUT_EVENT_CLICK1] = "INPUT_EVENT_CLICKx1",
        [INPUT_EVENT_CLICK2] = "INPUT_EVENT_CLICKx2", [INPUT_EVENT_CLICK3] = "INPUT_EVENT_CLICKx3",
        [INPUT_EVENT_CLICK4] = "INPUT_EVENT_CLICKx4", [INPUT_EVENT_CLICK5] = "INPUT_EVENT_CLICKx5",
        [INPUT_EVENT_HOLD] = "INPUT_EVENT_HOLD",      [INPUT_EVENT_DONE] = "INPUT_EVENT_DONE"
    };

    ESP_LOGI(TAG, "input event GPIO %d: %s", pin_num, events[event]);
    switch (event) {
    case INPUT_EVENT_CLICK1: {
        TRGBW_Value value_now;
        if (supla_channel_get_value(arg, &value_now, sizeof(value_now)) != SUPLA_RESULT_TRUE) {
            ESP_LOGE(TAG, "Failed to read light value");
            break;
        }
        if (value_now.brightness > 0) {
            rgbw->brightness = 0;
        } else {
            rgbw->brightness = 100;
            rgbw->whiteTemperature = 0;
        }
        if (rgbw_channel_set_value(arg, &new_value) != SUPLA_RESULT_TRUE)
            ESP_LOGE(TAG, "Failed to toggle light");
        break;
    }
    case INPUT_EVENT_HOLD:
        break;
    default:
        break;
    }
}

esp_err_t board_early_init(void)
{
    settings_nvs_read(bsp->settings_pack);
    return ESP_OK;
}

esp_err_t board_supla_init(supla_dev_t *dev)
{
    setting_t *led_setting = settings_pack_find(bsp->settings_pack, LED_SETTINGS_GR, "ONLINE");
    const struct led_config gpio_led_conf = { .gpio = GPIO_NUM_19, .inv_logic = false };
    esp_err_t               err = led_init(&status_indicator_led, &gpio_led_conf);
    if (err != ESP_OK)
        return err;

    setting_t *proto_set = settings_pack_find(bsp->settings_pack, BLE_SETTINGS_GR, "PROTO");
    setting_t *group_set = settings_pack_find(bsp->settings_pack, BLE_SETTINGS_GR, "GROUP_ID");

    static button_t config_btn_conf = {
        .gpio = GPIO_NUM_0, .callback = button_cb //
    };
    button_init(&config_btn_conf);

    struct status_led_config led_conf = {
        .led = status_indicator_led,
        .online_set = led_setting ? led_setting->boolean.val : false //
    };
    status_led = supla_status_led_init(dev, &led_conf);
    if (!status_led) {
        err = led_delete(status_indicator_led);
        if (err != ESP_OK)
            ESP_LOGE(TAG, "Failed to clean up status LED: %s", esp_err_to_name(err));
        status_indicator_led = NULL;
        return ESP_FAIL;
    }

    static relay_t             power;
    static relay_gpio_config_t power_config = { .gpio_num = GPIO_NUM_26, .active_high = true };
    err = relay_gpio_init(&power, &power_config);
    if (err != ESP_OK)
        return err;
    err = cct_lampsmart_init(&lamp, proto_set ? proto_set->oneof.val : CCT_LAMPSMART_V3,
                             group_set ? group_set->num.val : 0x1234, &power);
    if (err != ESP_OK)
        return err;
    ble_channel = cct_channel_create(&lamp.cct);
    if (!ble_channel) {
        cct_lampsmart_deinit(&lamp);
        return ESP_FAIL;
    }

    static input_gpio_t switch_input;
    ESP_ERROR_CHECK(input_gpio_init(&switch_input, GPIO_NUM_27, GPIO_PULLUP_ONLY));
    struct generic_input_config sw_conf = {
        .input = &switch_input.input,
        .id = GPIO_NUM_27,
        .active_level = ACTIVE_LOW,
        .action_trigger_caps = SUPLA_ACTION_CAP_SHORT_PRESS_x1 | SUPLA_ACTION_CAP_SHORT_PRESS_x2 |
                               SUPLA_ACTION_CAP_SHORT_PRESS_x3 | SUPLA_ACTION_CAP_SHORT_PRESS_x4 |
                               SUPLA_ACTION_CAP_SHORT_PRESS_x5 | SUPLA_ACTION_CAP_HOLD,
        .related_channel = &ble_channel,
        .on_event_cb = switch_cb,
        .arg = ble_channel //
    };
    sw_channel = supla_generic_input_create(&sw_conf);
    if (!sw_channel) {
        ESP_LOGE(TAG, "Failed to create switch input channel");
        return ESP_FAIL;
    }

    if (supla_dev_add_channel(dev, ble_channel) != SUPLA_RESULT_TRUE ||
        supla_dev_add_channel(dev, sw_channel) != SUPLA_RESULT_TRUE)
        return ESP_FAIL;
    return settings_handler_register(settings_handler, &lamp);
}

esp_err_t board_on_config_mode_init(void)
{
    return ESP_OK;
}

esp_err_t board_on_config_mode_exit(void)
{
    return ESP_OK;
}

#endif /* CONFIG_BSP_SONOFF_MINI_R4 */
