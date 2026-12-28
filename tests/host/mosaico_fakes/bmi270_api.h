#pragma once
#include "driver/i2c_master.h"

#define BMI2_OK 0
#define BMI2_ACCEL 0
#define BMI2_GYRO 1
#define BMI2_TEMPERATURE_0_ADDR 0x22
#define BMI2_DRDY_GYR_MASK 0x40
#define BMI2_DRDY_ACC_MASK 0x80
#define BMI2_ACC_ODR_100HZ 8
#define BMI2_ACC_RANGE_4G 1
#define BMI2_ACC_NORMAL_AVG4 2
#define BMI2_GYR_ODR_100HZ 8
#define BMI2_GYR_RANGE_2000 0
#define BMI2_GYR_NORMAL_MODE 2
#define BMI2_PERF_OPT_MODE 1
#define BMI2_POWER_OPT_MODE 0
#define BMI2_GYRO_CROSS_SENS_ENABLE 2
#define BMI2_CRT_RTOSK_ENABLE 1

typedef struct bmi2_dev *bmi270_handle_t;
extern const uint8_t bmi270_config_file[];

struct bmi2_sens_config
{
    uint8_t type;
    union
    {
        struct
        {
            uint8_t odr, range, bwp, filter_perf, noise_perf;
        } acc, gyr;
    } cfg;
};

struct bmi2_sens_data
{
    uint8_t status;
    uint32_t sens_time;
    struct
    {
        int16_t x, y, z;
    } acc, gyr;
};

esp_err_t bmi270_sensor_create_from_master_bus_with_address(i2c_master_bus_handle_t bus,
        uint8_t address, bmi270_handle_t *handle, const uint8_t *file, uint64_t features);
esp_err_t bmi270_sensor_del(bmi270_handle_t *handle);
int8_t bmi2_get_sensor_config(struct bmi2_sens_config *config, uint8_t n, bmi270_handle_t dev);
int8_t bmi2_set_sensor_config(struct bmi2_sens_config *config, uint8_t n, bmi270_handle_t dev);
int8_t bmi2_sensor_enable(const uint8_t *sensors, uint8_t n, bmi270_handle_t dev);
int8_t bmi2_sensor_disable(const uint8_t *sensors, uint8_t n, bmi270_handle_t dev);
int8_t bmi2_get_sensor_data(struct bmi2_sens_data *data, bmi270_handle_t dev);
int8_t bmi2_get_regs(uint8_t address, uint8_t *data, uint16_t len, bmi270_handle_t dev);
