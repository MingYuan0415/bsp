#include "board_camera_descriptor.h"

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Recompute the little-endian CRC for [start, end_exclusive) at end_exclusive. */
static void _update_crc(uint8_t *raw, size_t start, size_t end_exclusive)
{
    uint16_t crc = _camera_crc16_modbus(raw + start, end_exclusive - start);

    raw[end_exclusive] = (uint8_t)(crc & 0xffU);
    raw[end_exclusive + 1U] = (uint8_t)(crc >> 8);
}

int main(void)
{
    static const uint8_t good[BOARD_CAMERA_DESCRIPTOR_BYTES] =
    {
        [0x00] = 'E',
        [0x01] = 'S',
        [0x02] = 'P',
        [0x03] = 0x07,
        [0x34] = 0x75,
        [0x35] = 0x7a,
        [0x3e] = 0x40,
        [0x3f] = 0x0B,
        [0x84] = 0x24,
        [0x85] = 0x09,
    };
    uint8_t raw[BOARD_CAMERA_DESCRIPTOR_BYTES];
    uint8_t unaligned[BOARD_CAMERA_DESCRIPTOR_BYTES + 1U];

    assert(board_camera_descriptor_valid(good, sizeof(good)));
    assert(board_camera_descriptor_valid(good, sizeof(good) + 10U));

    assert(!board_camera_descriptor_valid(NULL, sizeof(good)));
    assert(!board_camera_descriptor_valid(NULL, 0U));
    assert(!board_camera_descriptor_valid(good, 0U));
    assert(!board_camera_descriptor_valid(good, BOARD_CAMERA_DESCRIPTOR_BYTES - 1U));

    for (size_t i = 0; i < 4U; ++i)
    {
        memcpy(raw, good, sizeof(raw));
        raw[i] ^= 0x01U;
        _update_crc(raw, 0U, 0x34U);
        assert(!board_camera_descriptor_valid(raw, sizeof(raw)));
    }

    /* Data and CRC mutations in each protected interval must be rejected. */
    const size_t mutations[] = { 0x10U, 0x34U, 0x38U, 0x3eU, 0x42U, 0x84U };
    for (size_t i = 0; i < sizeof(mutations) / sizeof(mutations[0]); ++i)
    {
        memcpy(raw, good, sizeof(raw));
        raw[mutations[i]] ^= 0x40U;
        assert(!board_camera_descriptor_valid(raw, sizeof(raw)));
    }

    /* Parameter length 64 is accepted once the matching CRC is updated. */
    memcpy(raw, good, sizeof(raw));
    raw[0x42] = 64U;
    _update_crc(raw, 0x40U, 0x84U);
    assert(board_camera_descriptor_valid(raw, sizeof(raw)));

    /* Oversized parameter length is rejected even with valid CRCs. */
    memcpy(raw, good, sizeof(raw));
    raw[0x42] = 65U;
    _update_crc(raw, 0x40U, 0x84U);
    assert(!board_camera_descriptor_valid(raw, sizeof(raw)));

    raw[0x42] = 0x40U;
    raw[0x43] = 0x01U;
    _update_crc(raw, 0x40U, 0x84U);
    assert(!board_camera_descriptor_valid(raw, sizeof(raw)));

    /* Unaligned buffers are handled without wide or struct loads. */
    memset(unaligned, 0xa5, sizeof(unaligned));
    memcpy(unaligned + 1U, good, sizeof(good));
    assert(board_camera_descriptor_valid(unaligned + 1U, sizeof(good)));
    assert(!board_camera_descriptor_valid(unaligned + 1U, sizeof(good) - 1U));

    return 0;
}
