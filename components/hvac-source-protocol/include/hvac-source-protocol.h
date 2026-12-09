/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef HVAC_SOURCE_PROTOCOL_H_
#define HVAC_SOURCE_PROTOCOL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <esp_err.h>

#define HVAC_SOURCE_PROTOCOL_DEFAULT_PORT 45830
#define HVAC_SOURCE_PROTOCOL_KEY_MIN_LEN 16
#define HVAC_SOURCE_PROTOCOL_KEY_MAX_LEN 64
#define HVAC_SOURCE_PROTOCOL_FRAME_SIZE 45

esp_err_t hvac_source_protocol_encode(uint32_t group_id, bool enabled, uint32_t sequence,
                                      const uint8_t *key, size_t key_len,
                                      uint8_t frame[HVAC_SOURCE_PROTOCOL_FRAME_SIZE]);
esp_err_t hvac_source_protocol_decode(const uint8_t *frame, size_t frame_len, const uint8_t *key,
                                      size_t key_len, uint32_t *group_id, bool *enabled,
                                      uint32_t *sequence);

#endif /* HVAC_SOURCE_PROTOCOL_H_ */
