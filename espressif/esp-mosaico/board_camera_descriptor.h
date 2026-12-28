#ifndef __BOARD_CAMERA_DESCRIPTOR_H__
#define __BOARD_CAMERA_DESCRIPTOR_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BOARD_CAMERA_DESCRIPTOR_BYTES 0x86U

static inline uint16_t _camera_load_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint16_t _camera_crc16_modbus(const uint8_t *data, size_t length)
{
    uint16_t crc = 0xffffU;

    for (size_t i = 0; i < length; ++i)
    {
        crc ^= data[i];
        for (unsigned bit = 0; bit < 8U; ++bit)
        {
            if ((crc & 1U) != 0U)
            {
                crc = (uint16_t)((crc >> 1) ^ 0xA001U);
            }
            else
            {
                crc = (uint16_t)(crc >> 1);
            }
        }
    }

    return crc;
}

/**
 * @brief Validate an ESP-Mosaico camera EEPROM descriptor.
 *
 * @param raw Pointer to the raw descriptor bytes (byte-aligned access only).
 * @param length Number of available bytes; must be at least 134.
 * @return true when magic, board type, CRCs and parameter length are valid.
 */
static inline bool board_camera_descriptor_valid(const uint8_t *raw, size_t length)
{
    if (raw == NULL || length < BOARD_CAMERA_DESCRIPTOR_BYTES)
    {
        return false;
    }

    if (raw[0] != (uint8_t)'E' || raw[1] != (uint8_t)'S' || raw[2] != (uint8_t)'P' ||
            raw[3] != 0x07U)
    {
        return false;
    }

    if (_camera_load_le16(raw + 0x34) != _camera_crc16_modbus(raw, 0x34U) ||
            _camera_load_le16(raw + 0x3e) != _camera_crc16_modbus(raw + 0x36, 0x08U) ||
            _camera_load_le16(raw + 0x84) != _camera_crc16_modbus(raw + 0x40, 0x44U))
    {
        return false;
    }

    return _camera_load_le16(raw + 0x42) <= 64U;
}

#endif
