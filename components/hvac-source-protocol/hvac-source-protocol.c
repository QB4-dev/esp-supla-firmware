/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "hvac-source-protocol.h"

#include <string.h>

#include <mbedtls/md.h>

#define FRAME_AUTHENTICATED_SIZE 13

static void write_u32_be(uint8_t *destination, uint32_t value)
{
    destination[0] = (uint8_t)(value >> 24);
    destination[1] = (uint8_t)(value >> 16);
    destination[2] = (uint8_t)(value >> 8);
    destination[3] = (uint8_t)value;
}

static uint32_t read_u32_be(const uint8_t *source)
{
    return ((uint32_t)source[0] << 24) | ((uint32_t)source[1] << 16) | ((uint32_t)source[2] << 8) |
           source[3];
}

static esp_err_t calculate_hmac(const uint8_t *key, size_t key_len, const uint8_t *data,
                                size_t data_len, uint8_t digest[32])
{
    const mbedtls_md_info_t *md_info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!md_info || mbedtls_md_hmac(md_info, key, key_len, data, data_len, digest) != 0)
        return ESP_FAIL;
    return ESP_OK;
}

esp_err_t hvac_source_protocol_encode(uint32_t group_id, bool enabled, uint32_t sequence,
                                      const uint8_t *key, size_t key_len,
                                      uint8_t frame[HVAC_SOURCE_PROTOCOL_FRAME_SIZE])
{
    if (!key || key_len < HVAC_SOURCE_PROTOCOL_KEY_MIN_LEN ||
        key_len > HVAC_SOURCE_PROTOCOL_KEY_MAX_LEN || !frame)
        return ESP_ERR_INVALID_ARG;

    memcpy(frame, "RHV1", 4);
    write_u32_be(&frame[4], group_id);
    frame[8] = enabled ? 1 : 0;
    write_u32_be(&frame[9], sequence);
    return calculate_hmac(key, key_len, frame, FRAME_AUTHENTICATED_SIZE,
                          &frame[FRAME_AUTHENTICATED_SIZE]);
}

esp_err_t hvac_source_protocol_decode(const uint8_t *frame, size_t frame_len, const uint8_t *key,
                                      size_t key_len, uint32_t *group_id, bool *enabled,
                                      uint32_t *sequence)
{
    uint8_t expected_hmac[32];
    uint8_t difference = 0;

    if (!frame || !key || key_len < HVAC_SOURCE_PROTOCOL_KEY_MIN_LEN ||
        key_len > HVAC_SOURCE_PROTOCOL_KEY_MAX_LEN || !group_id || !enabled || !sequence)
        return ESP_ERR_INVALID_ARG;
    if (frame_len != HVAC_SOURCE_PROTOCOL_FRAME_SIZE || memcmp(frame, "RHV1", 4) != 0 ||
        frame[8] > 1)
        return ESP_ERR_INVALID_RESPONSE;

    esp_err_t err = calculate_hmac(key, key_len, frame, FRAME_AUTHENTICATED_SIZE, expected_hmac);
    if (err != ESP_OK)
        return err;
    for (size_t i = 0; i < sizeof(expected_hmac); i++)
        difference |= expected_hmac[i] ^ frame[FRAME_AUTHENTICATED_SIZE + i];
    if (difference != 0)
        return ESP_ERR_INVALID_RESPONSE;

    *group_id = read_u32_be(&frame[4]);
    *enabled = frame[8] != 0;
    *sequence = read_u32_be(&frame[9]);
    return ESP_OK;
}
