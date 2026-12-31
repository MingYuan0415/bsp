#ifndef __BOARD_DISPLAY_PROFILE_H__
#define __BOARD_DISPLAY_PROFILE_H__

#define BOARD_LCD_HOR_RES                   (480U)
#define BOARD_LCD_VER_RES                   (480U)
/* H0216F002AMT004-1 V1 mechanical drawing, active area (A.A) 38.39 mm and
 * unmarked tolerance +/-0.20 mm. Approximate the four A.A corners with
 * 6.0 mm arcs for the content inset and simulator mask. */
#define BOARD_LCD_ACTIVE_WIDTH_UM           (38390U)
#define BOARD_LCD_ACTIVE_HEIGHT_UM          (38390U)
#define BOARD_LCD_CORNER_RADIUS_UM          (6000U)
#define BOARD_LCD_CORNER_TOLERANCE_UM       (200U)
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
