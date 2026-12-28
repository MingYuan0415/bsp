#ifndef __BOARD_AUDIO_PINS_H__
#define __BOARD_AUDIO_PINS_H__

#include "driver/gpio.h"

#define BOARD_AUDIO_I2S_MCLK_GPIO GPIO_NUM_54
#define BOARD_AUDIO_I2S_BCLK_GPIO GPIO_NUM_37
#define BOARD_AUDIO_I2S_LRCK_GPIO GPIO_NUM_49
#define BOARD_AUDIO_I2S_DOUT_GPIO GPIO_NUM_52
#define BOARD_AUDIO_I2S_DIN_GPIO  GPIO_NUM_40
#define BOARD_AUDIO_PA_GPIO       GPIO_NUM_45
#define BOARD_AUDIO_CODEC_ADDRESS (0x19U << 1)
/* NS4150B Av = 300 kOhm / Rin. R28 and R29 are 100 kOhm on both boards.
 * Use 3.3 V for the shared codec gain calculation to leave battery headroom. */
#define BOARD_AUDIO_CODEC_PA_GAIN_DB (9.54f)
#define BOARD_AUDIO_CODEC_NO_DAC_REF (true)

#endif /* __BOARD_AUDIO_PINS_H__ */
