#pragma once
#include "driver/i2c_master.h"

#define BMI2_OK 0
#define BMI2_ACCEL 0
#define BMI2_GYRO 1
#define BMI2_TEMPERATURE_0_ADDR 0x22
#define BMI2_INT_STATUS_0_ADDR 0x1c
#define BMI2_DRDY_GYR_MASK 0x40
#define BMI2_DRDY_ACC_MASK 0x80
#define BMI2_ACC_ODR_100HZ 8
#define BMI2_ACC_ODR_50HZ 7
#define BMI2_ACC_RANGE_4G 1
#define BMI2_ACC_NORMAL_AVG4 2
#define BMI2_GYR_ODR_100HZ 8
#define BMI2_GYR_RANGE_2000 0
#define BMI2_GYR_NORMAL_MODE 2
#define BMI2_PERF_OPT_MODE 1
#define BMI2_POWER_OPT_MODE 0
#define BMI2_GYRO_CROSS_SENS_ENABLE 2
#define BMI2_CRT_RTOSK_ENABLE 1
#define BMI2_WRIST_WEAR_WAKE_UP 20
#define BMI270_WRIST_WAKE_UP_STATUS_MASK 0x08
#define BMI2_ENABLE 1
#define BMI2_DISABLE 0
#define BMI2_INT_NONE 0
#define BMI2_INT1 1
#define BMI2_INT_INPUT_DISABLE 0
#define BMI2_INT_ACTIVE_LOW 0
#define BMI2_INT_OPEN_DRAIN 1
#define BMI2_INT_OUTPUT_ENABLE 1
#define BMI2_INT_LATCH 1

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

struct bmi2_int_pin_config
{
    uint8_t pin_type, int_latch;
    struct
    {
        uint8_t input_en, lvl, od, output_en;
    } pin_cfg[2];
};

struct bmi2_sens_int_config
{
    uint8_t type, hw_int_pin;
};

esp_err_t bmi270_sensor_create_from_master_bus_with_address(i2c_master_bus_handle_t bus,
        uint8_t address, bmi270_handle_t *handle, const uint8_t *file, uint64_t features);
esp_err_t bmi270_sensor_del(bmi270_handle_t *handle);
int8_t bmi2_get_sensor_config(struct bmi2_sens_config *config, uint8_t n, bmi270_handle_t dev);
int8_t bmi2_set_sensor_config(struct bmi2_sens_config *config, uint8_t n, bmi270_handle_t dev);
int8_t bmi2_sensor_enable(const uint8_t *sensors, uint8_t n, bmi270_handle_t dev);
int8_t bmi2_sensor_disable(const uint8_t *sensors, uint8_t n, bmi270_handle_t dev);
int8_t bmi270_sensor_enable(const uint8_t *sensors, uint8_t n, bmi270_handle_t dev);
int8_t bmi270_sensor_disable(const uint8_t *sensors, uint8_t n, bmi270_handle_t dev);
int8_t bmi2_get_sensor_data(struct bmi2_sens_data *data, bmi270_handle_t dev);
int8_t bmi2_get_regs(uint8_t address, uint8_t *data, uint16_t len, bmi270_handle_t dev);
int8_t bmi2_set_int_pin_config(const struct bmi2_int_pin_config *config, bmi270_handle_t dev);
int8_t bmi2_get_int_status(uint16_t *status, bmi270_handle_t dev);
int8_t bmi270_map_feat_int(const struct bmi2_sens_int_config *config, uint8_t n, bmi270_handle_t dev);
int8_t bmi2_set_adv_power_save(uint8_t enable, bmi270_handle_t dev);
