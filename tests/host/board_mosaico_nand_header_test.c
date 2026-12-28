#include "board_nand_volume.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

_Static_assert(BOARD_NAND_HEADER_BYTES == 32U, "header must be exactly 32 bytes");
_Static_assert(BOARD_NAND_MIN_PAGES == 512U, "minimum volume page count changed");

static const uint32_t supported_page_sizes[] = {2048U, 4096U};
static int failures;

#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #condition); \
            ++failures; \
        } \
    } while (0)

static uint64_t capacity_for_volume(uint32_t page_size, uint32_t volume_pages)
{
    return ((uint64_t)volume_pages + 1U) * page_size;
}

static void check_encoded(uint32_t page_size, uint32_t volume_pages,
                          const uint8_t expected[BOARD_NAND_HEADER_BYTES])
{
    uint8_t storage[BOARD_NAND_HEADER_BYTES + 2U];
    memset(storage, 0xCC, sizeof(storage));
    storage[0] = 0xA5U;
    storage[BOARD_NAND_HEADER_BYTES + 1U] = 0x5AU;

    board_nand_header_encode(storage + 1U, page_size, volume_pages);

    CHECK(storage[0] == 0xA5U);
    CHECK(storage[BOARD_NAND_HEADER_BYTES + 1U] == 0x5AU);
    CHECK(memcmp(storage + 1U, expected, BOARD_NAND_HEADER_BYTES) == 0);
}

static void check_format(void)
{
    static const uint8_t expected_2k[BOARD_NAND_HEADER_BYTES] =
    {
        'M', 'i', 'c', 'r', 'o', 'T', 'e', 'c', 'h', 'F', 'A', 'T', 1, 0, 0, 0,
        0x00, 0x08, 0x00, 0x00,
        0xFF, 0xF7, 0xFF, 0xFF,
        0x58, 0x02, 0x00, 0x00,
        0xA7, 0xFD, 0xFF, 0xFF
    };
    static const uint8_t expected_4k[BOARD_NAND_HEADER_BYTES] =
    {
        'M', 'i', 'c', 'r', 'o', 'T', 'e', 'c', 'h', 'F', 'A', 'T', 1, 0, 0, 0,
        0x00, 0x10, 0x00, 0x00,
        0xFF, 0xEF, 0xFF, 0xFF,
        0x58, 0x02, 0x00, 0x00,
        0xA7, 0xFD, 0xFF, 0xFF
    };

    check_encoded(2048U, 600U, expected_2k);
    check_encoded(4096U, 600U, expected_4k);
}

static void check_round_trip_and_capacity(void)
{
    for (size_t i = 0; i < sizeof(supported_page_sizes) / sizeof(supported_page_sizes[0]); ++i)
    {
        const uint32_t page_size = supported_page_sizes[i];
        const uint32_t pages = 600U;
        uint8_t header[BOARD_NAND_HEADER_BYTES];

        board_nand_header_encode(header, page_size, pages);

        CHECK(board_nand_header_decode(header, page_size,
                                       capacity_for_volume(page_size, pages)) == pages);
        CHECK(board_nand_header_decode(header, page_size,
                                       capacity_for_volume(page_size, pages + 100U)) == pages);
        CHECK(board_nand_header_decode(header, page_size,
                                       capacity_for_volume(page_size, pages - 1U)) == 0U);
        CHECK(board_nand_header_decode(header, page_size,
                                       (uint64_t)pages * page_size + page_size - 1U) == 0U);
    }
}

static void check_minimum(void)
{
    const uint32_t page_size = 2048U;
    uint8_t header[BOARD_NAND_HEADER_BYTES];

    board_nand_header_encode(header, page_size, BOARD_NAND_MIN_PAGES - 1U);
    CHECK(board_nand_header_decode(header, page_size,
                                   capacity_for_volume(page_size, BOARD_NAND_MIN_PAGES + 10U)) == 0U);

    board_nand_header_encode(header, page_size, BOARD_NAND_MIN_PAGES);
    CHECK(board_nand_header_decode(header, page_size,
                                   capacity_for_volume(page_size, BOARD_NAND_MIN_PAGES)) == BOARD_NAND_MIN_PAGES);
}

static void check_wrong_page(void)
{
    const uint32_t pages = 600U;
    uint8_t header[BOARD_NAND_HEADER_BYTES];

    board_nand_header_encode(header, 2048U, pages);
    CHECK(board_nand_header_decode(header, 2048U,
                                   capacity_for_volume(2048U, pages)) == pages);
    CHECK(board_nand_header_decode(header, 4096U,
                                   capacity_for_volume(4096U, pages)) == 0U);

    board_nand_header_encode(header, 4096U, pages);
    CHECK(board_nand_header_decode(header, 2048U,
                                   capacity_for_volume(2048U, pages)) == 0U);

    CHECK(board_nand_header_decode(header, 1024U, UINT64_MAX) == 0U);
    CHECK(board_nand_header_decode(header, 8192U, UINT64_MAX) == 0U);
}

static void check_blank(void)
{
    uint8_t header[BOARD_NAND_HEADER_BYTES];

    memset(header, 0x00, sizeof(header));
    CHECK(board_nand_header_decode(header, 2048U, UINT64_MAX) == 0U);

    memset(header, 0xFF, sizeof(header));
    CHECK(board_nand_header_decode(header, 4096U, UINT64_MAX) == 0U);
}

static void check_single_bit_corruptions(void)
{
    const uint32_t pages = 600U;

    for (size_t i = 0; i < sizeof(supported_page_sizes) / sizeof(supported_page_sizes[0]); ++i)
    {
        const uint32_t page_size = supported_page_sizes[i];
        const uint64_t disk_size = capacity_for_volume(page_size, pages);
        uint8_t original[BOARD_NAND_HEADER_BYTES];
        uint8_t corrupted[BOARD_NAND_HEADER_BYTES];

        board_nand_header_encode(original, page_size, pages);
        CHECK(board_nand_header_decode(original, page_size, disk_size) == pages);

        for (size_t byte = 0; byte < BOARD_NAND_HEADER_BYTES; ++byte)
        {
            for (unsigned bit = 0; bit < 8U; ++bit)
            {
                memcpy(corrupted, original, sizeof(corrupted));
                corrupted[byte] ^= (uint8_t)(1U << bit);
                CHECK(board_nand_header_decode(corrupted, page_size, disk_size) == 0U);
            }
        }
    }
}

static void check_truncated_prefixes(void)
{
    /* A non-zero high page byte keeps the valid final header byte from being erased. */
    const uint32_t pages = 0x01000000U;

    for (size_t i = 0; i < sizeof(supported_page_sizes) / sizeof(supported_page_sizes[0]); ++i)
    {
        const uint32_t page_size = supported_page_sizes[i];
        const uint64_t disk_size = capacity_for_volume(page_size, pages);
        uint8_t header[BOARD_NAND_HEADER_BYTES];
        uint8_t prefix[BOARD_NAND_HEADER_BYTES];

        board_nand_header_encode(header, page_size, pages);
        CHECK(board_nand_header_decode(header, page_size, disk_size) == pages);

        for (size_t length = 0; length < BOARD_NAND_HEADER_BYTES; ++length)
        {
            memset(prefix, 0xFF, sizeof(prefix));
            memcpy(prefix, header, length);
            CHECK(board_nand_header_decode(prefix, page_size, disk_size) == 0U);
        }
    }
}

static void check_overflow(void)
{
    const uint32_t page_size = 2048U;
    uint8_t header[BOARD_NAND_HEADER_BYTES];

    board_nand_header_encode(header, page_size, UINT32_MAX);
    CHECK(board_nand_header_decode(header, page_size,
                                   (uint64_t)UINT32_MAX * page_size) == 0U);
    CHECK(board_nand_header_decode(header, page_size,
                                   ((uint64_t)UINT32_MAX + 1U) * page_size) == UINT32_MAX);
    CHECK(board_nand_header_decode(header, page_size, UINT64_MAX) == UINT32_MAX);

    board_nand_header_encode(header, page_size, UINT32_MAX - 1U);
    CHECK(board_nand_header_decode(header, page_size,
                                   (uint64_t)UINT32_MAX * page_size) == UINT32_MAX - 1U);
}

int main(void)
{
    check_format();
    check_round_trip_and_capacity();
    check_minimum();
    check_wrong_page();
    check_blank();
    check_single_bit_corruptions();
    check_truncated_prefixes();
    check_overflow();

    return failures == 0 ? 0 : 1;
}
