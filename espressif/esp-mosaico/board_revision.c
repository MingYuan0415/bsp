#include "board_revision.h"

#include <stddef.h>

static const board_revision_t s_board_revision_entries[] =
{
    {
        .hw_version = 0x0100,
        .lcd_clk = 44,
        .lcd_rst = 42,
        .i2c_sda = 0,
        .i2c_scl = 1,
        .codec_power = 56,
        .status_led = 3,
    },
    {
        .hw_version = 0x0102,
        .lcd_clk = 42,
        .lcd_rst = 44,
        .i2c_sda = 56,
        .i2c_scl = 3,
        .codec_power = -1,
        .status_led = -1,
    },
};

const board_revision_t *board_revision_lookup(uint16_t hw_version)
{
    size_t count = sizeof(s_board_revision_entries) / sizeof(s_board_revision_entries[0]);

    for (size_t i = 0; i < count; ++i)
    {
        if (s_board_revision_entries[i].hw_version == hw_version)
        {
            return &s_board_revision_entries[i];
        }
    }

    return NULL;
}
