#ifndef __BOARD_NAND_VOLUME_H__
#define __BOARD_NAND_VOLUME_H__

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* Logical page zero is outside the FAT volume. It is the final write after
 * a successful format, verification and flush. All fields are little-endian. */
#define BOARD_NAND_HEADER_BYTES 32U
#define BOARD_NAND_MIN_PAGES 512U

static inline void _nand_store_word(uint8_t *out, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
    {
        out[i] = (uint8_t)(value >> (8U * i));
    }
}

/** @brief Encode the committed MicroTech volume header for logical page zero. */
static inline void board_nand_header_encode(uint8_t header[BOARD_NAND_HEADER_BYTES],
        uint32_t page_size, uint32_t volume_pages)
{
    static const uint8_t signature[16] =
    {
        'M', 'i', 'c', 'r', 'o', 'T', 'e', 'c', 'h', 'F', 'A', 'T', 1, 0, 0, 0
    };
    memcpy(header, signature, sizeof(signature));
    _nand_store_word(header + 16, page_size);
    _nand_store_word(header + 20, ~page_size);
    _nand_store_word(header + 24, volume_pages);
    _nand_store_word(header + 28, ~volume_pages);
}

/** @brief Return the validated FAT page count, or zero for foreign or torn media. */
static inline uint32_t board_nand_header_decode(const uint8_t header[BOARD_NAND_HEADER_BYTES],
        uint32_t page_size, uint64_t disk_size)
{
    if (page_size != 2048U && page_size != 4096U)
    {
        return 0;
    }
    uint32_t pages = 0;
    for (unsigned i = 0; i < 4; ++i)
    {
        pages |= (uint32_t)header[24 + i] << (8U * i);
    }
    if (pages < BOARD_NAND_MIN_PAGES || pages >= disk_size / page_size)
    {
        return 0;
    }
    uint8_t expected[BOARD_NAND_HEADER_BYTES];
    board_nand_header_encode(expected, page_size, pages);
    return memcmp(header, expected, sizeof(expected)) == 0 ? pages : 0;
}

#endif /* __BOARD_NAND_VOLUME_H__ */
