#include "rgbw-pca9632.h"
#include <pca9632.h>

static esp_err_t set_dimmer(void *context, const rgbw_value_t *value)
{
    rgbw_pca9632_t *led = context;
    if (value->mode != RGBW_DIMMER)
        return ESP_ERR_NOT_SUPPORTED;
    // Independent dimmers historically use a 0..100 duty, unlike the full fixture.
    return pca9632_set_pwm(led->device, led->output, value->brightness);
}

static esp_err_t set_fixture(void *context, const rgbw_value_t *value)
{
    rgbw_pca9632_t *led = context;
    i2c_dev_t      *dev = led->device;
    uint8_t         w = value->brightness * 255 / 100;
    switch (value->mode) {
    case RGBW_DIMMER:
        return pca9632_set_pwm_all(dev, w, w, w, w);
    case RGBW_RGB:
    case RGBW_RGB_WHITE: {
        uint8_t r = value->red * value->color_brightness / 100;
        uint8_t g = value->green * value->color_brightness / 100;
        uint8_t b = value->blue * value->color_brightness / 100;
        if (value->mode == RGBW_RGB)
            w = 0;
        switch (led->rgbw_map) {
        case RGBW_MAP_RGBW:
            return pca9632_set_pwm_all(dev, r, g, b, w);
        case RGBW_MAP_GBRW:
            return pca9632_set_pwm_all(dev, g, b, r, w);
        case RGBW_MAP_GRBW:
            return pca9632_set_pwm_all(dev, g, r, b, w);
        case RGBW_MAP_GRWB:
            return pca9632_set_pwm_all(dev, g, r, w, b);
        case RGBW_MAP_BRGW:
            return pca9632_set_pwm_all(dev, b, r, g, w);
        }
        return ESP_ERR_INVALID_ARG;
    }
    case RGBW_CCT: {
        uint8_t cold = (value->temperature * 255 / 100) * value->brightness / 100;
        uint8_t warm = ((100 - value->temperature) * 255 / 100) * value->brightness / 100;
        switch (led->cct_map) {
        case CCT_MAP_WWCC:
            return pca9632_set_pwm_all(dev, warm, warm, cold, cold);
        case CCT_MAP_WCWC:
            return pca9632_set_pwm_all(dev, warm, cold, warm, cold);
        case CCT_MAP_CWCW:
            return pca9632_set_pwm_all(dev, cold, warm, cold, warm);
        case CCT_MAP_CCWW:
            return pca9632_set_pwm_all(dev, cold, cold, warm, warm);
        }
        return ESP_ERR_INVALID_ARG;
    }
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }
}

esp_err_t rgbw_pca9632_device_init(i2c_dev_t *device, i2c_port_t port, gpio_num_t sda,
                                   gpio_num_t scl)
{
    esp_err_t err = pca9632_init_desc(device, PCA9632_I2C_ADDR, port, sda, scl);
    if (err != ESP_OK)
        return err;
    err = pca9632_init(device);
    if (err == ESP_OK)
        err = pca9632_set_output_params(device, true, OUTDRV_TOTEM_POLE);
    if (err == ESP_OK)
        err = pca9632_set_pwm_all(device, 0, 0, 0, 0);
    if (err != ESP_OK)
        pca9632_free_desc(device);
    return err;
}

esp_err_t rgbw_pca9632_init(rgbw_pca9632_t *led, i2c_dev_t *device, rgbw_mapping_t rgbw_map,
                            cct_mapping_t cct_map)
{
    static const rgbw_backend_t backend = { .set = set_fixture };
    if (!led || !device || (unsigned)rgbw_map > RGBW_MAP_BRGW || (unsigned)cct_map > CCT_MAP_CCWW)
        return ESP_ERR_INVALID_ARG;
    led->device = device;
    led->rgbw_map = rgbw_map;
    led->cct_map = cct_map;
    return rgbw_init(&led->light, &backend, led);
}

esp_err_t rgbw_pca9632_dimmer_init(rgbw_pca9632_t *led, i2c_dev_t *device, uint8_t output)
{
    static const rgbw_backend_t backend = { .set = set_dimmer };
    if (!led || !device || output >= 4)
        return ESP_ERR_INVALID_ARG;
    led->device = device;
    led->output = output;
    return rgbw_init(&led->light, &backend, led);
}
