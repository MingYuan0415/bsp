#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include "board_usb_sequence.h"

static void _expect_opposite_pulse(bool first_dtr, bool first_rts,
                                   bool second_dtr, bool second_rts, int64_t gap_us, bool expected)
{
    board_usb_sequence_t state = {0};
    const int64_t start_us = 1000000;

    assert(!board_usb_sequence_feed(&state, first_dtr, first_rts, start_us));
    assert(board_usb_sequence_feed(&state, second_dtr, second_rts,
                                   start_us + gap_us) == expected);
}

static void test_open_close_both_lines_never_reset(void)
{
    board_usb_sequence_t state = {0};

    assert(!board_usb_sequence_feed(&state, true, true, 100000));
    assert(!board_usb_sequence_feed(&state, false, false, 140000));
    assert(!board_usb_sequence_feed(&state, true, true, 1600000));
    assert(!board_usb_sequence_feed(&state, false, false, 1640000));
    assert(!board_usb_sequence_feed(&state, true, true, 3200000));
    assert(!board_usb_sequence_feed(&state, false, false, 3240000));
}

static void test_usb_serial_jtag_pulses_both_directions(void)
{
    _expect_opposite_pulse(true, false, false, true, 40000, true);
    _expect_opposite_pulse(false, true, true, false, 40000, true);
    _expect_opposite_pulse(true, false, false, true, 500000, true);
    _expect_opposite_pulse(false, true, true, false, 500000, true);
}

static void test_classic_hold_pulses_both_directions(void)
{
    board_usb_sequence_t state = {0};

    assert(!board_usb_sequence_feed(&state, true, false, 1000000));
    assert(!board_usb_sequence_feed(&state, true, true, 1010000));
    assert(board_usb_sequence_feed(&state, false, true, 1040000));

    state = (board_usb_sequence_t)
    {
        0
    };
    assert(!board_usb_sequence_feed(&state, false, true, 1000000));
    assert(!board_usb_sequence_feed(&state, true, true, 1010000));
    assert(board_usb_sequence_feed(&state, true, false, 1040000));
}

static void test_repeated_reports(void)
{
    board_usb_sequence_t state = {0};
    const int64_t start_us = 1000000;

    assert(!board_usb_sequence_feed(&state, true, false, start_us));
    assert(!board_usb_sequence_feed(&state, true, false, start_us + 1000000));
    assert(!board_usb_sequence_feed(&state, true, false, start_us + 1490000));
    assert(!board_usb_sequence_feed(&state, false, true, start_us + 1540000));
    assert(board_usb_sequence_feed(&state, true, false, start_us + 1580000));

    state = (board_usb_sequence_t)
    {
        0
    };
    assert(!board_usb_sequence_feed(&state, false, false, start_us));
    assert(!board_usb_sequence_feed(&state, false, false, start_us + 40000));
    assert(!board_usb_sequence_feed(&state, false, false, start_us + 1500000));
}

static void test_intermediate_both_asserted(void)
{
    board_usb_sequence_t state = {0};

    assert(!board_usb_sequence_feed(&state, true, false, 1000000));
    assert(!board_usb_sequence_feed(&state, true, true, 1050000));
    assert(board_usb_sequence_feed(&state, false, true, 1100000));

    state = (board_usb_sequence_t)
    {
        0
    };
    assert(!board_usb_sequence_feed(&state, true, false, 1000000));
    assert(!board_usb_sequence_feed(&state, true, true, 2400000));
    assert(!board_usb_sequence_feed(&state, false, true, 2510000));
}

static void test_cancelled_by_line_zero(void)
{
    board_usb_sequence_t state = {0};

    assert(!board_usb_sequence_feed(&state, true, false, 1000000));
    assert(!board_usb_sequence_feed(&state, false, false, 1020000));
    assert(!board_usb_sequence_feed(&state, false, true, 1080000));
    assert(board_usb_sequence_feed(&state, true, false, 1120000));

    state = (board_usb_sequence_t)
    {
        0
    };
    assert(!board_usb_sequence_feed(&state, false, true, 1000000));
    assert(!board_usb_sequence_feed(&state, false, false, 1020000));
    assert(!board_usb_sequence_feed(&state, true, false, 1080000));
    assert(board_usb_sequence_feed(&state, false, true, 1120000));
}

static void test_tolerated_window_inclusive(void)
{
    _expect_opposite_pulse(true, false, false, true, 40000, true);
    _expect_opposite_pulse(false, true, true, false, 40000, true);
    _expect_opposite_pulse(true, false, false, true, 1500000, true);
    _expect_opposite_pulse(false, true, true, false, 1500000, true);
}

static void test_outside_window_ignored(void)
{
    _expect_opposite_pulse(true, false, false, true, 39999, false);
    _expect_opposite_pulse(false, true, true, false, 39999, false);
    _expect_opposite_pulse(true, false, false, true, 1500001, false);
    _expect_opposite_pulse(false, true, true, false, 1500001, false);
}

static void test_cdc_restart_is_explicit_and_session_local(void)
{
    board_usb_sequence_t state = {0};
    const char incomplete[] = "MT-RESTART\n\x1bMT-RESTART?\n\x1bMT-";
    assert(!board_usb_sequence_feed(&state, true, true, 0));
    for (size_t i = 0; i < sizeof(incomplete) - 1U; ++i)
    {
        assert(!board_usb_restart_feed(&state, incomplete[i]));
    }
    assert(!board_usb_sequence_feed(&state, false, false, 100000));
    assert(!board_usb_sequence_feed(&state, true, true, 200000));
    const char after_open[] = "RESTART\n\x1b\x1bMT-RESTART\n";
    for (size_t i = 0; i < sizeof(after_open) - 1U; ++i)
    {
        assert(board_usb_restart_feed(&state, after_open[i]) == (i == sizeof(after_open) - 2U));
    }
    assert(!board_usb_restart_feed(&state, '\n'));

    /* A host can write with both modem lines low. A repeated report of
     * both lines low must still discard the old client's prefix. */
    assert(!board_usb_sequence_feed(&state, false, false, 300000));
    assert(!board_usb_restart_feed(&state, '\x1b'));
    assert(!board_usb_sequence_feed(&state, false, false, 400000));
    const char suffix[] = "MT-RESTART\n";
    for (size_t i = 0; i < sizeof(suffix) - 1U; ++i)
    {
        assert(!board_usb_restart_feed(&state, suffix[i]));
    }
}

int main(void)
{
    test_cdc_restart_is_explicit_and_session_local();
    test_open_close_both_lines_never_reset();
    test_usb_serial_jtag_pulses_both_directions();
    test_classic_hold_pulses_both_directions();
    test_repeated_reports();
    test_intermediate_both_asserted();
    test_cancelled_by_line_zero();
    test_tolerated_window_inclusive();
    test_outside_window_ignored();
    return 0;
}
