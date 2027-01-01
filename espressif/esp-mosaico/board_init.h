#ifndef __BOARD_INIT_H__
#define __BOARD_INIT_H__

#include "bsp_hal.h"
#include "board_revision.h"
#include "board_display_profile.h"
#include "driver/i2c_master.h"

#define BOARD_SHUTDOWN_GPIO GPIO_NUM_57
#define BOARD_RAIL_GPIO GPIO_NUM_60
#define BOARD_IMU_ADDRESS 0x69U
#define BOARD_CAMERA_LEFT_CONNECTOR "H2"

#define BOARD_SENSOR_INT GPIO_NUM_2
#define BOARD_INPUT_HOME_GPIO GPIO_NUM_7
#define BOARD_POWER_KEY_GPIO GPIO_NUM_61
#define BOARD_INPUT_PIN_MASK ((1ULL << BOARD_INPUT_HOME_GPIO) | (1ULL << BOARD_POWER_KEY_GPIO))

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Initialize this revision's peripherals and register HAL operations. */
esp_err_t board_init(void);
/** @brief Release RTC inputs and sample the latched interrupt before sensor reset. */
void board_sleep_wake(i2c_master_bus_handle_t bus);
/** @brief Release peripherals in reverse ownership order. */
esp_err_t board_deinit(void);
/** @brief Return capabilities registered during this boot. */
bsp_capabilities_t board_get_capabilities(void);
/** @brief Report AI, BOOT and the optional shared sensor wake line. */
bsp_wakeup_descriptor_t board_get_wakeup_descriptor(void);
/** @brief Stop the common key sampler. */
esp_err_t board_input_deinit(void);
/** @brief Open the panel and touch using the shared I2C bus. */
esp_err_t board_display_init(const board_revision_t *revision, i2c_master_bus_handle_t bus);
/** @brief Close the panel and touch after releasing the UI lease. */
esp_err_t board_display_deinit(void);
/** @brief Register gauge, motion and diagnostic hardware on the shared bus. */
esp_err_t board_sensors_init(const board_revision_t *revision, i2c_master_bus_handle_t bus,
                             bsp_capabilities_t *capabilities);
/** @brief Stop diagnostics and remove sensor devices. */
esp_err_t board_sensors_deinit(void);

#ifdef __cplusplus
}
#endif
#endif /* __BOARD_INIT_H__ */
