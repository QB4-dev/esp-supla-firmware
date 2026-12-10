/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/tm1621.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#ifdef CONFIG_IDF_TARGET_ESP8266
#include <rom/ets_sys.h>
#define tm1621_delay_us(us) ets_delay_us(us)
#else
#include <esp_rom_sys.h>
#define tm1621_delay_us(us) esp_rom_delay_us(us)
#endif

#define BUS_HALF_PERIOD_US 10

#define ID_COMMAND 0x4 /* 0b100 */
#define ID_WRITE 0x5   /* 0b101 */

#define CMD_SYS_DIS 0x00
#define CMD_SYS_EN 0x01
#define CMD_LCD_OFF 0x02
#define CMD_LCD_ON 0x03
#define CMD_TIMER_DIS 0x04
#define CMD_WDT_DIS 0x05
#define CMD_TONE_OFF 0x08
#define CMD_BIAS_1_3_4COM 0x29
#define CMD_IRQ_DIS 0x80

#define RAM_SIZE_BYTES 16 /* 32 addresses x 4 bits */
/* Sonoff panels are wired to SEG16..SEG31; each byte covers two addresses. */
#define PANEL_ADDRESS 16
#define PANEL_SIZE_BYTES 8
#define CELLS_PER_ROW 4
#define ROWS 2

/* Segment bits of a top-row cell; bottom-row cells use a remapped order. */
#define SEG_A 0x01 /* top */
#define SEG_F 0x02 /* upper left */
#define SEG_E 0x04 /* lower left */
#define SEG_D 0x08 /* bottom */
#define SEG_B 0x10 /* upper right */
#define SEG_G 0x20 /* middle */
#define SEG_C 0x40 /* lower right */
#define SEG_DP 0x80

struct tm1621 {
    struct tm1621_config config;
    SemaphoreHandle_t    lock;
    uint8_t              cells[ROWS][CELLS_PER_ROW];
    uint32_t             icons;
};

static const struct {
    uint32_t icon;
    uint8_t  byte;
    uint8_t  mask;
} icon_map[] = {
    { TM1621_ICON_FAHRENHEIT, 1, 0x80 }, { TM1621_ICON_CELSIUS, 3, 0x80 },
    { TM1621_ICON_KWH, 4, 0x08 },        { TM1621_ICON_HUMIDITY, 6, 0x08 },
    { TM1621_ICON_VOLTAGE, 7, 0x08 },
};

#define ICON_MASK                                                                            \
    (TM1621_ICON_CELSIUS | TM1621_ICON_FAHRENHEIT | TM1621_ICON_HUMIDITY | TM1621_ICON_VOLTAGE | \
     TM1621_ICON_KWH)

static int glyph_segments(char c)
{
    switch (c) {
    case '0': return SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F;
    case '1': return SEG_B | SEG_C;
    case '2': return SEG_A | SEG_B | SEG_D | SEG_E | SEG_G;
    case '3': return SEG_A | SEG_B | SEG_C | SEG_D | SEG_G;
    case '4': return SEG_B | SEG_C | SEG_F | SEG_G;
    case '5': return SEG_A | SEG_C | SEG_D | SEG_F | SEG_G;
    case 'S':
    case 's': return SEG_A | SEG_C | SEG_D | SEG_F | SEG_G;
    case '6': return SEG_A | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G;
    case '7': return SEG_A | SEG_B | SEG_C;
    case '8': return SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G;
    case '9': return SEG_A | SEG_B | SEG_C | SEG_D | SEG_F | SEG_G;
    case ' ': return 0;
    case '-': return SEG_G;
    case '_': return SEG_D;
    case 'A':
    case 'a': return SEG_A | SEG_B | SEG_C | SEG_E | SEG_F | SEG_G;
    case 'B':
    case 'b': return SEG_C | SEG_D | SEG_E | SEG_F | SEG_G;
    case 'C': return SEG_A | SEG_D | SEG_E | SEG_F;
    case 'c': return SEG_D | SEG_E | SEG_G;
    case 'D':
    case 'd': return SEG_B | SEG_C | SEG_D | SEG_E | SEG_G;
    case 'E':
    case 'e': return SEG_A | SEG_D | SEG_E | SEG_F | SEG_G;
    case 'F':
    case 'f': return SEG_A | SEG_E | SEG_F | SEG_G;
    case 'H': return SEG_B | SEG_C | SEG_E | SEG_F | SEG_G;
    case 'h': return SEG_C | SEG_E | SEG_F | SEG_G;
    case 'L':
    case 'l': return SEG_D | SEG_E | SEG_F;
    case 'N':
    case 'n': return SEG_C | SEG_E | SEG_G;
    case 'O':
    case 'o': return SEG_C | SEG_D | SEG_E | SEG_G;
    case 'P':
    case 'p': return SEG_A | SEG_B | SEG_E | SEG_F | SEG_G;
    case 'R':
    case 'r': return SEG_E | SEG_G;
    case 'T':
    case 't': return SEG_D | SEG_E | SEG_F | SEG_G;
    case 'U': return SEG_B | SEG_C | SEG_D | SEG_E | SEG_F;
    case 'u': return SEG_C | SEG_D | SEG_E;
    default: return -1;
    }
}

/* Bottom-row cells are wired mirrored; entry n is the target bit for top-row bit n. */
static uint8_t to_bottom_row_wiring(uint8_t segments)
{
    static const uint8_t bottom_bit[8] = { 7, 6, 5, 4, 2, 1, 0, 3 };
    uint8_t              out = 0;

    for (int bit = 0; bit < 8; bit++) {
        if (segments & (1U << bit))
            out |= 1U << bottom_bit[bit];
    }
    return out;
}

static esp_err_t encode_text(const char *text, uint8_t cells[CELLS_PER_ROW])
{
    uint8_t glyphs[CELLS_PER_ROW];
    int     count = 0;
    int     dp_after = -1;

    memset(cells, 0, CELLS_PER_ROW);
    if (!text)
        return ESP_OK;

    for (const char *p = text; *p; p++) {
        if (*p == '.') {
            if (dp_after >= 0 || count == 0)
                return ESP_ERR_INVALID_ARG;
            dp_after = count - 1;
            continue;
        }
        int segments = glyph_segments(*p);
        if (segments < 0 || count == CELLS_PER_ROW)
            return ESP_ERR_INVALID_ARG;
        glyphs[count++] = segments;
    }
    /* The panel has a decimal point only between the third and fourth cell. */
    if (dp_after >= 0 && dp_after != count - 2)
        return ESP_ERR_INVALID_ARG;

    int offset = CELLS_PER_ROW - count;
    for (int i = 0; i < count; i++)
        cells[offset + i] = glyphs[i];
    if (dp_after >= 0)
        cells[offset + dp_after] |= SEG_DP;
    return ESP_OK;
}

/* The controller latches DATA on the rising edge of WR. */
static void bus_write_bit(const struct tm1621 *dev, bool level)
{
    gpio_set_level(dev->config.wr_gpio, 0);
    gpio_set_level(dev->config.data_gpio, level);
    tm1621_delay_us(BUS_HALF_PERIOD_US);
    gpio_set_level(dev->config.wr_gpio, 1);
    tm1621_delay_us(BUS_HALF_PERIOD_US);
}

static void bus_write_msb_first(const struct tm1621 *dev, uint32_t value, int bits)
{
    while (bits-- > 0)
        bus_write_bit(dev, (value >> bits) & 1);
}

static void bus_begin(const struct tm1621 *dev)
{
    gpio_set_level(dev->config.cs_gpio, 0);
    tm1621_delay_us(BUS_HALF_PERIOD_US / 2);
}

static void bus_end(const struct tm1621 *dev)
{
    gpio_set_level(dev->config.cs_gpio, 1);
    tm1621_delay_us(BUS_HALF_PERIOD_US / 2);
    gpio_set_level(dev->config.data_gpio, 1);
}

static void send_command(const struct tm1621 *dev, uint8_t command)
{
    bus_begin(dev);
    bus_write_msb_first(dev, ID_COMMAND, 3);
    bus_write_msb_first(dev, command, 8);
    bus_write_bit(dev, 0); /* don't-care bit */
    bus_end(dev);
}

/* Each byte fills two consecutive 4-bit addresses, data bit 0 first. */
static void write_ram(const struct tm1621 *dev, uint8_t address, const uint8_t *data, size_t len)
{
    bus_begin(dev);
    bus_write_msb_first(dev, ID_WRITE, 3);
    bus_write_msb_first(dev, address, 6);
    for (size_t i = 0; i < len; i++) {
        for (int bit = 0; bit < 8; bit++)
            bus_write_bit(dev, (data[i] >> bit) & 1);
    }
    bus_end(dev);
}

static void flush(const struct tm1621 *dev)
{
    uint8_t ram[PANEL_SIZE_BYTES];

    for (int i = 0; i < CELLS_PER_ROW; i++) {
        ram[i] = dev->cells[TM1621_ROW_TOP][i];
        ram[PANEL_SIZE_BYTES - 1 - i] = to_bottom_row_wiring(dev->cells[TM1621_ROW_BOTTOM][i]);
    }
    for (size_t i = 0; i < sizeof(icon_map) / sizeof(icon_map[0]); i++) {
        if (dev->icons & icon_map[i].icon)
            ram[icon_map[i].byte] |= icon_map[i].mask;
    }
    write_ram(dev, PANEL_ADDRESS, ram, sizeof(ram));
}

static bool gpio_is_output_capable(gpio_num_t gpio)
{
    return gpio >= 0 && gpio < GPIO_NUM_MAX;
}

esp_err_t tm1621_init(tm1621_t *dev, const struct tm1621_config *config)
{
    static const uint8_t init_commands[] = {
        CMD_SYS_EN, CMD_BIAS_1_3_4COM, CMD_TIMER_DIS, CMD_WDT_DIS, CMD_TONE_OFF, CMD_IRQ_DIS,
    };
    static const uint8_t blank_ram[RAM_SIZE_BYTES] = { 0 };
    struct tm1621       *data;
    uint64_t             pin_mask;
    esp_err_t            err;

    if (!dev || !config || !gpio_is_output_capable(config->data_gpio) ||
        !gpio_is_output_capable(config->cs_gpio) || !gpio_is_output_capable(config->wr_gpio) ||
        (config->rd_gpio != GPIO_NUM_NC && !gpio_is_output_capable(config->rd_gpio)))
        return ESP_ERR_INVALID_ARG;

    *dev = NULL;
    data = calloc(1, sizeof(*data));
    if (!data)
        return ESP_ERR_NO_MEM;
    data->config = *config;
    data->lock = xSemaphoreCreateMutex();
    if (!data->lock) {
        free(data);
        return ESP_ERR_NO_MEM;
    }

    pin_mask = (1ULL << config->data_gpio) | (1ULL << config->cs_gpio) |
               (1ULL << config->wr_gpio);
    if (config->rd_gpio != GPIO_NUM_NC)
        pin_mask |= 1ULL << config->rd_gpio;

    const gpio_config_t io_conf = {
        .pin_bit_mask = pin_mask,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&io_conf);
    if (err != ESP_OK) {
        vSemaphoreDelete(data->lock);
        free(data);
        return err;
    }

    gpio_set_level(config->cs_gpio, 1);
    gpio_set_level(config->wr_gpio, 1);
    gpio_set_level(config->data_gpio, 1);
    if (config->rd_gpio != GPIO_NUM_NC)
        gpio_set_level(config->rd_gpio, 1);

    for (size_t i = 0; i < sizeof(init_commands); i++)
        send_command(data, init_commands[i]);
    write_ram(data, 0, blank_ram, sizeof(blank_ram));
    send_command(data, CMD_LCD_ON);

    *dev = data;
    return ESP_OK;
}

static esp_err_t update(tm1621_t dev, int row, const uint8_t *cells, const uint32_t *icons)
{
    if (xSemaphoreTake(dev->lock, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    if (cells)
        memcpy(dev->cells[row], cells, CELLS_PER_ROW);
    if (icons)
        dev->icons = *icons;
    flush(dev);
    xSemaphoreGive(dev->lock);
    return ESP_OK;
}

esp_err_t tm1621_set_text(tm1621_t dev, enum tm1621_row row, const char *text)
{
    uint8_t   cells[CELLS_PER_ROW];
    esp_err_t err;

    if (!dev || (row != TM1621_ROW_TOP && row != TM1621_ROW_BOTTOM))
        return ESP_ERR_INVALID_ARG;

    err = encode_text(text, cells);
    if (err != ESP_OK)
        return err;
    return update(dev, row, cells, NULL);
}

esp_err_t tm1621_set_number(tm1621_t dev, enum tm1621_row row, float value)
{
    char    text[16];
    uint8_t cells[CELLS_PER_ROW];

    if (!dev || (row != TM1621_ROW_TOP && row != TM1621_ROW_BOTTOM))
        return ESP_ERR_INVALID_ARG;

    if (fabsf(value) < 0.05f)
        value = 0.0f; /* avoid "-0.0" */

    snprintf(text, sizeof(text), "%.1f", value);
    if (encode_text(text, cells) != ESP_OK) {
        snprintf(text, sizeof(text), "%.0f", value);
        if (encode_text(text, cells) != ESP_OK)
            encode_text("----", cells);
    }
    return update(dev, row, cells, NULL);
}

esp_err_t tm1621_set_icons(tm1621_t dev, uint32_t icons)
{
    if (!dev || (icons & ~ICON_MASK))
        return ESP_ERR_INVALID_ARG;
    return update(dev, TM1621_ROW_TOP, NULL, &icons);
}

esp_err_t tm1621_clear(tm1621_t dev)
{
    if (!dev)
        return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(dev->lock, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    memset(dev->cells, 0, sizeof(dev->cells));
    dev->icons = 0;
    flush(dev);
    xSemaphoreGive(dev->lock);
    return ESP_OK;
}

esp_err_t tm1621_delete(tm1621_t dev)
{
    if (!dev)
        return ESP_ERR_INVALID_ARG;
    if (xSemaphoreTake(dev->lock, portMAX_DELAY) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    send_command(dev, CMD_LCD_OFF);
    send_command(dev, CMD_SYS_DIS);
    xSemaphoreGive(dev->lock);
    vSemaphoreDelete(dev->lock);
    free(dev);
    return ESP_OK;
}
