#include "board_revision.h"

#include <assert.h>
#include <stddef.h>

static void test_board_revision_lookup_known(void)
{
    const board_revision_t *rev = board_revision_lookup(0x0100);

    assert(rev != NULL);
    assert(rev->hw_version == 0x0100);
    assert(rev->lcd_clk == 44);
    assert(rev->lcd_rst == 42);
    assert(rev->i2c_sda == 0);
    assert(rev->i2c_scl == 1);
    assert(rev->codec_power == 56);
    assert(rev->status_led == 3);

    rev = board_revision_lookup(0x0102);
    assert(rev != NULL);
    assert(rev->hw_version == 0x0102);
    assert(rev->lcd_clk == 42);
    assert(rev->lcd_rst == 44);
    assert(rev->i2c_sda == 56);
    assert(rev->i2c_scl == 3);
    assert(rev->codec_power == -1);
    assert(rev->status_led == -1);
}

static void test_board_revision_lookup_unknown(void)
{
    assert(board_revision_lookup(0x0000) == NULL);
    assert(board_revision_lookup(0x0101) == NULL);
    assert(board_revision_lookup(0xFFFF) == NULL);
}

int main(void)
{
    test_board_revision_lookup_known();
    test_board_revision_lookup_unknown();
    return 0;
}
