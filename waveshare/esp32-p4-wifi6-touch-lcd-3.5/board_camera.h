#ifndef __BOARD_CAMERA_H__
#define __BOARD_CAMERA_H__

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"

#include "bsp_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief OV5647 sensor output width; ISP RGB565 output keeps this geometry. */
#define BOARD_CAMERA_WIDTH            (1280U)
/** @brief OV5647 2x2 binning output height; 45 fps sensor timing profile. */
#define BOARD_CAMERA_HEIGHT           (960U)
/** @brief Sensor frame-rate profile in frames per second (informational). */
#define BOARD_CAMERA_FPS              (45U)

/** @brief CSI RESET is not routed to a P4 GPIO (pulled high on the carrier). */
#define BOARD_CAMERA_RESET_PIN        (GPIO_NUM_NC)
/** @brief CSI PWDN is not routed to a P4 GPIO. */
#define BOARD_CAMERA_PWDN_PIN         (GPIO_NUM_NC)

/** @brief On-chip LDO channel powering the MIPI PHY / camera analog rail. */
#define BOARD_CAMERA_CSI_LDO_CHAN     (3)
/** @brief Output voltage of the CSI LDO in millivolts (2.5 V). */
#define BOARD_CAMERA_CSI_LDO_MV       (2500)

/** @brief SCCB clock on the shared I2C0 bus (GPIO7 SDA / GPIO8 SCL). */
#define BOARD_CAMERA_SCCB_FREQ_HZ     (400000U)

/**
 * @brief Probe OV5647 over MIPI-CSI on the board's shared I2C bus.
 *
 * Acquires on-chip LDO channel 3 at 2500 mV, initializes esp_video MIPI-CSI +
 * ISP with `init_sccb = false` on the caller-owned I2C bus, unconnected
 * reset/pwdn and `dont_init_ldo = true`, then opens the MIPI-CSI capture node,
 * checks its capabilities and verifies the driver-detected sensor format
 * (RAW10 1280x960 @ 45 fps, 2 MIPI lanes). The capture stream is left OFF;
 * consumers call start() explicitly. This function never creates or deletes
 * the I2C master bus.
 *
 * On failure, board_camera_deinit() rolls back acquired resources; any
 * resource whose release fails remains owned so a later retry can clean up.
 *
 * @param i2c_bus is the shared board I2C0 bus handle; ownership stays with the
 *                caller.
 *
 * @return ESP_OK on success; otherwise an ESP-IDF error.
 */
esp_err_t board_camera_init(i2c_master_bus_handle_t i2c_bus);

/**
 * @brief Stop streaming and tear down camera resources in dependency order.
 *
 * Runs stop -> close -> esp_video deinit -> LDO release -> mutex delete,
 * returning on the first failed step. HAL registry cleanup is handled by the
 * caller. Never deletes the caller's I2C master bus.
 *
 * @return ESP_OK on success; otherwise the failing step's error. That step's
 *         resource and its dependents remain owned for a later retry.
 */
esp_err_t board_camera_deinit(void);

/** @brief Return the camera operation table for HAL registration. */
const bsp_camera_ops_t *board_camera_get_ops(void);

/** @brief Report whether camera probe completed and the node is open. */
bool board_camera_is_available(void);

/** @brief Report whether any LDO/video/fd/buffer pool resource is still held. */
bool board_camera_has_resources(void);

#ifdef __cplusplus
}
#endif

#endif /* __BOARD_CAMERA_H__ */
