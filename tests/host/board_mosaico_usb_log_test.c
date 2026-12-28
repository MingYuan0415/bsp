#include "board_usb_log.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static uint8_t _pattern_byte(size_t position)
{
    return (uint8_t)((position * 31u) % 251u);
}

static void _fill_pattern(uint8_t *data, size_t size, size_t start)
{
    for (size_t i = 0; i < size; ++i)
    {
        data[i] = _pattern_byte(start + i);
    }
}

static void _test_peek_wrap_and_retention(void)
{
    board_usb_log_t log = {0};
    uint8_t first_bytes[12];
    uint8_t more_bytes[10];
    _fill_pattern(first_bytes, sizeof(first_bytes), 0);
    _fill_pattern(more_bytes, sizeof(more_bytes), sizeof(first_bytes));
    assert(board_usb_log_append(&log, first_bytes, sizeof(first_bytes), false));
    const uint8_t *first = NULL;
    assert(board_usb_log_peek(&log, &first) == sizeof(first_bytes));
    assert(board_usb_log_append(&log, more_bytes, sizeof(more_bytes), false));
    const uint8_t *combined = NULL;
    assert(board_usb_log_peek(&log, &combined) == sizeof(first_bytes) + sizeof(more_bytes));
    assert(combined == first);
    assert(memcmp(combined, first_bytes, sizeof(first_bytes)) == 0);
    assert(memcmp(combined + sizeof(first_bytes), more_bytes, sizeof(more_bytes)) == 0);

    board_usb_log_t ring = {0};
    uint8_t block[BOARD_USB_LOG_CHUNK];
    const size_t block_size = sizeof(block);
    size_t written = 0;
    bool full = false;
    for (size_t round = 0; round <= BOARD_USB_LOG_CAPACITY / sizeof(block); ++round)
    {
        _fill_pattern(block, block_size, written);
        if (!board_usb_log_append(&ring, block, block_size, false))
        {
            full = true;
            break;
        }
        written += block_size;
    }
    assert(full && written > block_size);

    const size_t drain_bytes = written / 3;
    size_t read_pos = 0;
    while (read_pos < drain_bytes)
    {
        const uint8_t *data = NULL;
        size_t available = board_usb_log_peek(&ring, &data);
        assert(available > 0);
        size_t take = available < 53 ? available : 53;
        if (take > drain_bytes - read_pos)
        {
            take = drain_bytes - read_pos;
        }
        for (size_t i = 0; i < take; ++i)
        {
            assert(data[i] == _pattern_byte(read_pos + i));
        }
        board_usb_log_consume(&ring, take);
        read_pos += take;
    }

    full = false;
    for (size_t round = 0; round <= BOARD_USB_LOG_CAPACITY / sizeof(block); ++round)
    {
        _fill_pattern(block, block_size, written);
        if (!board_usb_log_append(&ring, block, block_size, false))
        {
            full = true;
            break;
        }
        written += block_size;
    }
    assert(full);

    assert(written > BOARD_USB_LOG_CAPACITY);
    while (read_pos < written)
    {
        const uint8_t *data = NULL;
        size_t available = board_usb_log_peek(&ring, &data);
        assert(available > 0 && available <= written - read_pos);
        size_t take = available < 37 ? available : 37;
        for (size_t i = 0; i < take; ++i)
        {
            assert(data[i] == _pattern_byte(read_pos + i));
        }
        board_usb_log_consume(&ring, take);
        read_pos += take;
    }
    assert(read_pos == written);
}

static void _test_terminal_reserve(const char *terminal)
{
    uint8_t expected[BOARD_USB_LOG_CAPACITY];
    board_usb_log_t log = {0};
    const char boot[] = "boot id=0123456789abcdef reason=SW";
    size_t expected_size = sizeof(boot) - 1;
    memcpy(expected, boot, expected_size);
    assert(board_usb_log_append(&log, boot, sizeof(boot) - 1, false));

    uint8_t block[128];
    bool full = false;
    for (size_t round = 0; round <= BOARD_USB_LOG_CAPACITY / sizeof(block); ++round)
    {
        _fill_pattern(block, sizeof(block), expected_size);
        if (!board_usb_log_append(&log, block, sizeof(block), false))
        {
            full = true;
            break;
        }
        assert(expected_size + sizeof(block) < sizeof(expected));
        memcpy(expected + expected_size, block, sizeof(block));
        expected_size += sizeof(block);
    }
    assert(full && expected_size > sizeof(boot) - 1);
    const size_t remaining = BOARD_USB_LOG_CAPACITY - BOARD_USB_LOG_CHUNK - expected_size;
    assert(remaining < sizeof(block));
    assert(board_usb_log_append(&log, block, remaining, false));
    memcpy(expected + expected_size, block, remaining);
    expected_size += remaining;

    assert(!board_usb_log_append(&log, block, sizeof(block), false));
    size_t terminal_size = strlen(terminal);
    assert(board_usb_log_append(&log, terminal, terminal_size, true));
    assert(expected_size + terminal_size < sizeof(expected));
    memcpy(expected + expected_size, terminal, terminal_size);
    expected_size += terminal_size;

    assert(!board_usb_log_append(&log, block, 1, false));

    size_t position = 0;
    while (position < expected_size)
    {
        const uint8_t *data = NULL;
        size_t available = board_usb_log_peek(&log, &data);
        assert(available > 0 && available <= expected_size - position);
        size_t take = available < 53 ? available : 53;
        assert(memcmp(data, expected + position, take) == 0);
        board_usb_log_consume(&log, take);
        position += take;
    }
    const uint8_t *tail = NULL;
    assert(board_usb_log_peek(&log, &tail) == 0);
}

int main(void)
{
    _test_peek_wrap_and_retention();
    _test_terminal_reserve("runtime ready: mosaico_reference");
    _test_terminal_reserve("runtime startup failed: ESP_FAIL");
    return 0;
}
