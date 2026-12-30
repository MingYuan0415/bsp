#ifndef __BOARD_DISPLAY_PROFILE_H__
#define __BOARD_DISPLAY_PROFILE_H__

#define BOARD_LCD_HOR_RES                   (480U)
#define BOARD_LCD_VER_RES                   (480U)
#define BOARD_LCD_SPI_CLOCK_HZ              (48000000U)
#define BOARD_LCD_SPI_DATA_LINES            (4U)
#define BOARD_LCD_BITS_PER_PIXEL            (16U)
#define BOARD_LCD_SPI_MAX_TRANSFER_LINES    (30U)
#define BOARD_LCD_DMA_MAX_FULL_LINES        (30U)
/* IDF 6.1 rounds 28,800 bytes up to eight 4,092-byte DMA descriptors.
 * Queue the entire 460,800-byte update without recycling a live slot. */
#define BOARD_LCD_SPI_TRANS_QUEUE_DEPTH     (15U)
#define BOARD_LCD_PSRAM_DMA_DIRECT          (1)
#define BOARD_LCD_TE_SYNC                   (1)

#endif /* __BOARD_DISPLAY_PROFILE_H__ */
