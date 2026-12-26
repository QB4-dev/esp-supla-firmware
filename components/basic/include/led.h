#ifndef LED_H_
#define LED_H_

#include <stdbool.h>
#include <stdint.h>
#include <esp_err.h>
#include <driver/gpio.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct led *led_t;

typedef struct {
    uint8_t r, g, b;
} led_rgb_t;

struct led_config {
    gpio_num_t gpio; /**< GPIO used to drive the LED output. */
    bool       inv_logic; /**< Invert LED logic level (true: active low, false: active high). */
};

/**
 * @brief Initialize an LED output.
 *
 * @param led Output handle populated on success.
 * @param config LED GPIO configuration.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t led_init(led_t *led, const struct led_config *config);

/**
 * @brief Set a steady LED state or start a repeating on/off pattern.
 *
 * A zero on-time means always off. A nonzero on-time with zero off-time means
 * always on.
 *
 * @param led Initialized LED handle.
 * @param on_ms On duration in milliseconds.
 * @param off_ms Off duration in milliseconds.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t led_set(led_t led, uint16_t on_ms, uint16_t off_ms);

/** Set an LED permanently on, stopping any active blink pattern. */
#define LED_ON(led) led_set((led), 1, 0)

/** Set an LED permanently off, stopping any active blink pattern. */
#define LED_OFF(led) led_set((led), 0, 1)

/**
 * @brief Stop blinking and release an LED instance.
 *
 * @param led Initialized LED handle.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t led_delete(led_t led);

#ifdef __cplusplus
}
#endif

#endif /* LED_H_ */
