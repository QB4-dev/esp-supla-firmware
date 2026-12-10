/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef TM1621_H_
#define TM1621_H_

#include <stdbool.h>
#include <stdint.h>
#include <esp_err.h>
#include <driver/gpio.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef GPIO_NUM_NC
#define GPIO_NUM_NC (-1)
#endif

/**
 * @brief TM1621 LCD driver handle.
 *
 * The driver targets the two-row, 4-digit panels used by Sonoff THR3xxD and
 * POWR3xxD devices. All functions are thread-safe.
 */
typedef struct tm1621 *tm1621_t;

/** @brief Display row. */
enum tm1621_row {
    TM1621_ROW_TOP,    /**< Upper row. */
    TM1621_ROW_BOTTOM, /**< Lower row. */
};

/** @brief Panel icons; combine with bitwise OR. Availability depends on the panel. */
enum tm1621_icon {
    TM1621_ICON_NONE = 0,
    TM1621_ICON_CELSIUS = 1 << 0,    /**< Top row degrees Celsius. */
    TM1621_ICON_FAHRENHEIT = 1 << 1, /**< Top row degrees Fahrenheit. */
    TM1621_ICON_HUMIDITY = 1 << 2,   /**< Bottom row %RH. */
    TM1621_ICON_VOLTAGE = 1 << 3,    /**< Volt (POWR3xxD panels). */
    TM1621_ICON_KWH = 1 << 4,        /**< kWh (POWR3xxD panels). */
};

/** @brief TM1621 GPIO configuration. */
struct tm1621_config {
    gpio_num_t data_gpio; /**< DATA line. */
    gpio_num_t cs_gpio;   /**< Chip select line (active low). */
    gpio_num_t wr_gpio;   /**< Write clock line. */
    gpio_num_t rd_gpio;   /**< Read clock line held high, or GPIO_NUM_NC if not wired. */
};

/**
 * @brief Initialize the controller and blank the display.
 *
 * @param dev Handle populated on success.
 * @param config GPIO configuration.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t tm1621_init(tm1621_t *dev, const struct tm1621_config *config);

/**
 * @brief Show text in a row.
 *
 * Text is right-aligned in 4 cells. Supported glyphs are digits, space, '-',
 * '_', and A b C c d E F H h L n o P r S t U u. A single '.' is allowed only
 * before the last glyph, as in "23.5".
 *
 * @param dev Initialized handle.
 * @param row Target row.
 * @param text Text to show; NULL or "" blanks the row.
 * @return ESP_OK on success, ESP_ERR_INVALID_ARG for unsupported text, or an
 *         ESP-IDF error code.
 */
esp_err_t tm1621_set_text(tm1621_t dev, enum tm1621_row row, const char *text);

/**
 * @brief Show a number in a row.
 *
 * Values are shown with one decimal place when they fit (-99.9 to 999.9),
 * otherwise rounded to an integer (-999 to 9999). NaN and values outside the
 * integer range are shown as "----".
 *
 * @param dev Initialized handle.
 * @param row Target row.
 * @param value Value to show.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t tm1621_set_number(tm1621_t dev, enum tm1621_row row, float value);

/**
 * @brief Replace the set of visible icons.
 *
 * @param dev Initialized handle.
 * @param icons Bitwise OR of tm1621_icon values.
 * @return ESP_OK on success, or ESP_ERR_INVALID_ARG for unknown icons.
 */
esp_err_t tm1621_set_icons(tm1621_t dev, uint32_t icons);

/**
 * @brief Blank both rows and all icons.
 *
 * @param dev Initialized handle.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t tm1621_clear(tm1621_t dev);

/**
 * @brief Turn the display off and release the handle.
 *
 * @param dev Initialized handle.
 * @return ESP_OK on success, or ESP_ERR_INVALID_ARG.
 */
esp_err_t tm1621_delete(tm1621_t dev);

#ifdef __cplusplus
}
#endif

#endif /* TM1621_H_ */
