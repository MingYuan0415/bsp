#ifndef __BOARD_REVISION_H__
#define __BOARD_REVISION_H__

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Static hardware revision pin and configuration map entry.
 */
typedef struct board_revision
{
    uint16_t hw_version;
    int lcd_clk;
    int lcd_rst;
    int i2c_sda;
    int i2c_scl;
    int codec_power;
    int status_led;
} board_revision_t;

/**
 * @brief Look up the immutable board revision description.
 *
 * @param hw_version Hardware revision value to resolve.
 * @return Matching immutable entry, or NULL when the revision is unknown.
 */
const board_revision_t *board_revision_lookup(uint16_t hw_version);

#ifdef __cplusplus
}
#endif

#endif /* __BOARD_REVISION_H__ */
