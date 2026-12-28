#ifndef __BOARD_CAMERA_H__
#define __BOARD_CAMERA_H__

#include "board_revision.h"
#include "bsp_hal.h"
#include "driver/i2c_master.h"

/** @brief Probe the optional H2 module. Only a confirmed camera adds a capability. */
esp_err_t board_camera_init(const board_revision_t *revision, i2c_master_bus_handle_t bus,
                            bsp_capabilities_t *capabilities);

/** @brief Shut down capture and detach H2 before the onboard bus is removed. */
esp_err_t board_camera_deinit(void);

#endif /* __BOARD_CAMERA_H__ */
