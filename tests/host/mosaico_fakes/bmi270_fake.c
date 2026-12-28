#include <assert.h>
#include <math.h>
#include <string.h>

#include "bmi270_api.h"
#include "mosaico_motion.h"

const uint8_t bmi270_config_file[] = {0};

static struct bmi2_dev
{
    bool attached;
    bool enabled;
    bool fail;
    int16_t temperature;
    uint8_t ready;
} s_device;

esp_err_t bmi270_sensor_create_from_master_bus_with_address(i2c_master_bus_handle_t bus,
        uint8_t address, bmi270_handle_t *handle, const uint8_t *file, uint64_t features)
{
    assert(bus && !s_device.attached && address == 0x69 && file == bmi270_config_file);
    assert(features == (BMI2_GYRO_CROSS_SENS_ENABLE | BMI2_CRT_RTOSK_ENABLE));
    s_device.attached = true;
    *handle = &s_device;
    return ESP_OK;
}

esp_err_t bmi270_sensor_del(bmi270_handle_t *handle)
{
    assert(*handle == &s_device && s_device.attached && !s_device.enabled);
    memset(&s_device, 0, sizeof(s_device));
    *handle = NULL;
    return ESP_OK;
}

int8_t bmi2_get_sensor_config(struct bmi2_sens_config *config, uint8_t n, bmi270_handle_t dev)
{
    assert(dev == &s_device && s_device.attached && n == 2);
    assert(config[0].type == BMI2_ACCEL && config[1].type == BMI2_GYRO);
    config[1].cfg.gyr.range = 3;
    return BMI2_OK;
}

int8_t bmi2_set_sensor_config(struct bmi2_sens_config *config, uint8_t n, bmi270_handle_t dev)
{
    assert(dev == &s_device && s_device.attached && n == 2);
    assert(config[0].type == BMI2_ACCEL && config[1].type == BMI2_GYRO);
    assert(config[0].cfg.acc.odr == BMI2_ACC_ODR_100HZ && config[0].cfg.acc.range == BMI2_ACC_RANGE_4G);
    assert(config[1].cfg.gyr.odr == BMI2_GYR_ODR_100HZ && config[1].cfg.gyr.range == BMI2_GYR_RANGE_2000);
    return BMI2_OK;
}

int8_t bmi2_sensor_enable(const uint8_t *sensors, uint8_t n, bmi270_handle_t dev)
{
    assert(dev == &s_device && dev->attached && !dev->enabled);
    assert(n == 2 && sensors[0] == BMI2_ACCEL && sensors[1] == BMI2_GYRO);
    dev->enabled = true;
    return BMI2_OK;
}

int8_t bmi2_sensor_disable(const uint8_t *sensors, uint8_t n, bmi270_handle_t dev)
{
    assert(dev == &s_device && dev->attached && dev->enabled);
    assert(n == 2 && sensors[0] == BMI2_ACCEL && sensors[1] == BMI2_GYRO);
    dev->enabled = false;
    return BMI2_OK;
}

int8_t bmi2_get_sensor_data(struct bmi2_sens_data *data, bmi270_handle_t dev)
{
    assert(dev == &s_device && dev->enabled);
    *data = (struct bmi2_sens_data)
    {
        .status = dev->ready,
        .acc = {8192, -16384, 0},
        .gyr = {-8192, 0, 16384},
        .sens_time = 0x123456,
    };
    return dev->fail ? -1 : BMI2_OK;
}

int8_t bmi2_get_regs(uint8_t address, uint8_t *data, uint16_t len, bmi270_handle_t dev)
{
    assert(dev == &s_device && dev->enabled && address == BMI2_TEMPERATURE_0_ADDR && len == 2);
    data[0] = (uint8_t)dev->temperature;
    data[1] = (uint16_t)dev->temperature >> 8;
    return BMI2_OK;
}

void mosaico_test_imu(const bsp_imu_ops_t *ops)
{
    bsp_imu_sample_t sample;
    bool active;
    assert(ops->is_available() && ops->configure(50) == ESP_ERR_NOT_SUPPORTED);
    assert(ops->get_interrupt_level(&active) == ESP_ERR_NOT_SUPPORTED);
    assert(ops->read(&sample) == ESP_ERR_INVALID_STATE);
    assert(ops->configure(100) == ESP_OK && ops->set_enabled(true) == ESP_OK);
    assert(ops->set_enabled(true) == ESP_OK && !ops->get_data_ready());
    s_device.ready = BMI2_DRDY_ACC_MASK;
    s_device.temperature = INT16_MIN;
    assert(ops->read(&sample) == ESP_OK && !sample.data_ready && isnan(sample.temperature_c));
    assert(sample.sequence == 1 && sample.sensor_timestamp == 0x123456);
    s_device.ready |= BMI2_DRDY_GYR_MASK;
    s_device.temperature = -768;
    assert(ops->read(&sample) == ESP_OK && sample.data_ready && ops->get_data_ready());
    assert(sample.timestamp_us == 987654 && sample.sequence == 2 && sample.temperature_c == 21.5f);
    assert(fabsf(sample.accel_mps2[0] - 9.80665f) < 0.0001f);
    assert(fabsf(sample.accel_mps2[1] + 19.6133f) < 0.0001f && sample.accel_mps2[2] == 0);
    assert(sample.gyro_dps[0] == -500 && sample.gyro_dps[1] == 0 && sample.gyro_dps[2] == 1000);
    s_device.fail = true;
    assert(ops->read(&sample) == ESP_FAIL && !ops->get_data_ready());
}

void mosaico_imu_assert_released(void)
{
    assert(!s_device.attached && !s_device.enabled);
}
