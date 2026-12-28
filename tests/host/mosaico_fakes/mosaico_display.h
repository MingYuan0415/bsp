#pragma once
#include <stdbool.h>

/** @brief Select panel wiring and optional touch initialization failure. */
void mosaico_display_expect(void *bus, int clk, int reset, bool fail_touch);
/** @brief Exercise public screen operations on an initialized board. */
void mosaico_display_test_screen(void);
/** @brief Verify display teardown before releasing the shared bus. */
void mosaico_display_assert_released(void);
