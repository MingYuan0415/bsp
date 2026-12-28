#ifndef __BOARD_MOSAICO_MEDIA_H__
#define __BOARD_MOSAICO_MEDIA_H__

#include "bsp_hal.h"
#include "esp_blockdev.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Register the onboard file volume with the BSP. */
esp_err_t board_media_init(void);
/** @brief Sync the mounted volume and release it after all VFS clients stop. */
esp_err_t board_media_deinit(void);

/** @brief Acquire SPI2 and return a caller-owned raw NAND block device. */
esp_err_t board_nand_open(esp_blockdev_handle_t *device);
/** @brief Release SPI2 after the caller releases the raw block device. */
esp_err_t board_nand_close(void);
/** @brief Refuse normal mounts when an earlier initialization was interrupted. */
esp_err_t board_nand_check_pending(void);
/** @brief Persist the initialization state outside the erased area. */
esp_err_t board_nand_set_pending(bool pending);

#ifdef __cplusplus
}
#endif
#endif /* __BOARD_MOSAICO_MEDIA_H__ */
