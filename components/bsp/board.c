#include <board.h>

__attribute__((weak)) esp_err_t board_early_init(void)
{
    return ESP_OK;
}

__attribute__((weak)) esp_err_t board_supla_init(supla_dev_t *dev)
{
    (void)dev;
    return ESP_OK;
}

__attribute__((weak)) esp_err_t board_on_config_mode_init(void)
{
    return ESP_OK;
}

__attribute__((weak)) esp_err_t board_on_config_mode_exit(void)
{
    return ESP_OK;
}

__attribute__((weak)) esp_err_t board_on_sleep_init(void)
{
    return ESP_OK;
}

__attribute__((weak)) esp_err_t board_on_sleep_resume(void)
{
    return ESP_OK;
}

__attribute__((weak)) esp_err_t board_on_update_init(void)
{
    return ESP_OK;
}

__attribute__((weak)) esp_err_t board_on_update_completed(void)
{
    return ESP_OK;
}

__attribute__((weak)) esp_err_t board_on_update_fail(void)
{
    return ESP_OK;
}