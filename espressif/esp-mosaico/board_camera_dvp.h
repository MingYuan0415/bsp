#ifndef __BOARD_CAMERA_DVP_H__
#define __BOARD_CAMERA_DVP_H__

#include "bsp_hal.h"

#define BOARD_CAMERA_WIDTH 640U
#define BOARD_CAMERA_HEIGHT 480U

/** @brief Open a VSYNC-delimited UYVY stream on the left expansion connector. */
esp_err_t board_camera_dvp_start(void);
/** @brief Cancel a waiter and stop DMA once all buffers have been returned. */
esp_err_t board_camera_dvp_stop(void);
/** @brief Borrow a complete frame. Only one acquisition may be pending or held. */
esp_err_t board_camera_dvp_acquire(bsp_camera_frame_t *frame, uint32_t timeout_ms);
/** @brief Recycle a borrowed DMA buffer, including while stop is pending. */
esp_err_t board_camera_dvp_release(bsp_camera_frame_t *frame);

#endif /* __BOARD_CAMERA_DVP_H__ */
