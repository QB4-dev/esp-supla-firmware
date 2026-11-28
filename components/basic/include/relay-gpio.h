#ifndef RELAY_GPIO_H_
#define RELAY_GPIO_H_

#include "relay.h"
#include <driver/gpio.h>

/**
 * @brief GPIO backend configuration.
 *
 * Keep this configuration alive until the relay is deinitialized because the
 * GPIO backend retains a pointer to it.
 */
typedef struct relay_gpio_config {
    gpio_num_t gpio_num; /**< GPIO pin driven by the relay. */
    bool active_high; /**< true when a high GPIO level turns the relay on. */
} relay_gpio_config_t;

/**
 * @brief Initialize a relay instance with the GPIO backend.
 *
 * The GPIO is configured as an output and initialized to the OFF level.
 *
 * @param relay Caller-owned relay instance.
 * @param config Persistent GPIO backend configuration.
 * @return ESP_OK on success, or an ESP-IDF error code.
 */
esp_err_t relay_gpio_init(relay_t *relay, relay_gpio_config_t *config);

#endif /* RELAY_GPIO_H_ */
