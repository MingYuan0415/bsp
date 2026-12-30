#ifndef __BOARD_MOSAICO_GAUGE_H__
#define __BOARD_MOSAICO_GAUGE_H__

#include "bsp_hal.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Nominal capacity of the built-in ESP-Mosaico cell, in mAh. */
#define BOARD_GAUGE_DESIGN_MAH 65U

/**
 * @brief Attach a BQ27220 to the board's existing I2C master bus.
 * @param bus Shared master handle, owned by board_init.
 * @return ESP_OK if the gauge acknowledged and was registered.
 */
esp_err_t board_gauge_init(i2c_master_bus_handle_t bus);

/**
 * @brief Check and, if needed, initialize the gauge's volatile capacity before sampling.
 * @return ESP_OK for a matching or verified profile, ESP_ERR_NOT_SUPPORTED for
 *         an unknown profile, or the first communication or verification error.
 */
esp_err_t board_gauge_configure_capacity(void);

/** @brief Release the gauge without changing its configuration. */
esp_err_t board_gauge_deinit(void);

/**
 * @brief Read a complete BQ27220 sample without writing a battery profile.
 * @param info Destination, invalidated before reading any command.
 * @return ESP_OK on success (including no battery), or the first read error.
 */
esp_err_t board_gauge_read(bsp_power_info_t *info);

/**
 * @brief Read one BQ27220 standard data command with no configuration writes.
 * @param metric Requested reading, units as named.
 * @param value Updated only on success.
 * @return ESP_OK on success, ESP_ERR_INVALID_RESPONSE for unavailable values,
 *         or an argument, missing gauge or bus error.
 */
esp_err_t board_gauge_read_metric(bsp_gauge_metric_t metric, int32_t *value);

#ifdef __cplusplus
}
#endif

#endif /* __BOARD_MOSAICO_GAUGE_H__ */
