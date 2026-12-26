#pragma once

#include <rollershutter.h>
#include <esp-tuya-mcu.h>

typedef struct {
    rollershutter_t       shutter;
    esp_tuya_mcu_handle_t mcu;
    void (*on_config)(void *arg);
    void                       *config_arg;
    rollershutter_position_cb_t listener;
    void                       *listener_arg;
} rollershutter_mp46_t;

esp_err_t rollershutter_mp46_init(rollershutter_mp46_t *drive, const tuya_mcu_uart_config_t *uart,
                                  void (*on_config)(void *), void *arg);
esp_err_t rollershutter_mp46_deinit(rollershutter_mp46_t *drive);
esp_err_t rollershutter_mp46_set_direction(rollershutter_mp46_t *drive, bool inverted);
esp_err_t rollershutter_mp46_set_pull_to_start(rollershutter_mp46_t *drive, bool enabled);
esp_err_t rollershutter_mp46_set_wifi_status(rollershutter_mp46_t *drive, uint8_t status);
