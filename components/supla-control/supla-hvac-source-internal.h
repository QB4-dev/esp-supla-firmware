/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef SUPLA_HVAC_SOURCE_INTERNAL_H_
#define SUPLA_HVAC_SOURCE_INTERNAL_H_

#include <stdint.h>

#include "include/supla-hvac-source.h"

#define SUPLA_HVAC_SOURCE_MAGIC 0x48565352u

typedef struct supla_hvac_source_backend {
    esp_err_t (*move_thermostat)(supla_channel_t *old_source_channel,
                                 supla_channel_t *new_source_channel,
                                 supla_channel_t *thermostat_channel);
} supla_hvac_source_backend_t;

typedef struct supla_hvac_source_channel {
    uint32_t                           magic;
    supla_channel_t                   *channel;
    const supla_hvac_source_backend_t *backend;
} supla_hvac_source_channel_t;

void supla_hvac_source_register(supla_channel_t *channel, supla_hvac_source_channel_t *source,
                                const supla_hvac_source_backend_t *backend);

#endif /* SUPLA_HVAC_SOURCE_INTERNAL_H_ */
