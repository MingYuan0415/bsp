#pragma once
#include "bsp_hal.h"

/** @brief Adjust one magnetic sample returned by the fake sensor. */
void mosaico_magnet_sample(unsigned index, float x, float y, float z, bool error);
/** @brief Control DRDY readiness of one magnetometer. */
void mosaico_magnet_ready(unsigned index, bool ready);
/** @brief Fail the next write of BMM150_POWERMODE_SLEEP on one magnetometer. */
void mosaico_magnet_fail_sleep(unsigned index);
/** @brief Set the raw burst bytes returned by one magnetometer. */
void mosaico_magnet_raw(unsigned index, const uint8_t raw[8]);
/** @brief Fail the next raw burst read of one magnetometer. */
void mosaico_magnet_fail_burst(unsigned index);
/** @brief Check both sensors' acquisition modes (bit i = running). */
void mosaico_magnet_assert_running(unsigned mask);
/** @brief Verify both magnetometer interfaces have been released. */
void mosaico_magnet_assert_released(void);
/** @brief Exercise the production IMU operations against the fake BMI270. */
void mosaico_test_imu(const bsp_imu_ops_t *ops);
/** @brief Check that the IMU was disabled and its handle released. */
void mosaico_imu_assert_released(void);
