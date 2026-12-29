#include <assert.h>
#include <math.h>
#include <string.h>

#include "bmi270_api.h"
#include "driver/gpio.h"
#include "mosaico_motion.h"

const uint8_t bmi270_config_file[] = {0};

static struct bmi2_dev
{
    bool attached;
    bool enabled;
    bool fail;
    int16_t temperature;
    uint8_t ready;
    bool wrist_armed;
    bool low_power_config;
    bool int_pin_enabled;
    bool feat_mapped;
    uint8_t adv_power_save;
    uint16_t int_status;
    int pin_level;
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
    assert(*handle == &s_device && s_device.attached && !s_device.enabled && !s_device.wrist_armed);
    memset(&s_device, 0, sizeof(s_device));
    *handle = NULL;
    return ESP_OK;
}

int8_t bmi2_get_sensor_config(struct bmi2_sens_config *config, uint8_t n, bmi270_handle_t dev)
{
    assert(dev == &s_device && s_device.attached);
    if (n == 1)
    {
        assert(config[0].type == BMI2_ACCEL);
        config[0].cfg.acc.range = BMI2_ACC_RANGE_4G;
        config[0].cfg.acc.filter_perf = BMI2_PERF_OPT_MODE;
        return BMI2_OK;
    }
    assert(n == 2);
    assert(config[0].type == BMI2_ACCEL && config[1].type == BMI2_GYRO);
    config[1].cfg.gyr.range = 3;
    return BMI2_OK;
}

int8_t bmi2_set_sensor_config(struct bmi2_sens_config *config, uint8_t n, bmi270_handle_t dev)
{
    assert(dev == &s_device && dev->attached);
    if (n == 1)
    {
        assert(config[0].type == BMI2_ACCEL);
        assert(config[0].cfg.acc.odr == BMI2_ACC_ODR_50HZ);
        assert(config[0].cfg.acc.range == BMI2_ACC_RANGE_4G);
        assert(config[0].cfg.acc.bwp == BMI2_ACC_NORMAL_AVG4);
        assert(config[0].cfg.acc.filter_perf == BMI2_POWER_OPT_MODE);
        dev->low_power_config = true;
        return BMI2_OK;
    }
    assert(n == 2);
    assert(config[0].type == BMI2_ACCEL && config[1].type == BMI2_GYRO);
    assert(config[0].cfg.acc.odr == BMI2_ACC_ODR_100HZ && config[0].cfg.acc.range == BMI2_ACC_RANGE_4G);
    assert(config[1].cfg.gyr.odr == BMI2_GYR_ODR_100HZ && config[1].cfg.gyr.range == BMI2_GYR_RANGE_2000);
    return BMI2_OK;
}

int8_t bmi2_sensor_enable(const uint8_t *sensors, uint8_t n, bmi270_handle_t dev)
{
    assert(dev == &s_device && dev->attached && n == 2);
    if (sensors[0] == BMI2_ACCEL && sensors[1] == BMI2_GYRO)
    {
        assert(!dev->enabled && !dev->wrist_armed);
        dev->enabled = true;
        return BMI2_OK;
    }
    assert(sensors[0] == BMI2_ACCEL && sensors[1] == BMI2_WRIST_WEAR_WAKE_UP);
    assert(!dev->enabled && !dev->wrist_armed);
    dev->wrist_armed = true;
    return BMI2_OK;
}

int8_t bmi2_sensor_disable(const uint8_t *sensors, uint8_t n, bmi270_handle_t dev)
{
    assert(dev == &s_device && dev->attached && n == 2);
    if (sensors[0] == BMI2_ACCEL && sensors[1] == BMI2_GYRO)
    {
        assert(dev->enabled);
        dev->enabled = false;
        return BMI2_OK;
    }
    assert(sensors[0] == BMI2_ACCEL && sensors[1] == BMI2_WRIST_WEAR_WAKE_UP);
    assert(dev->wrist_armed);
    dev->wrist_armed = false;
    return BMI2_OK;
}

int8_t bmi270_sensor_enable(const uint8_t *sensors, uint8_t n, bmi270_handle_t dev)
{
    return bmi2_sensor_enable(sensors, n, dev);
}

int8_t bmi270_sensor_disable(const uint8_t *sensors, uint8_t n, bmi270_handle_t dev)
{
    return bmi2_sensor_disable(sensors, n, dev);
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

int8_t bmi2_set_int_pin_config(const struct bmi2_int_pin_config *config, bmi270_handle_t dev)
{
    assert(dev == &s_device && dev->attached && config != NULL);
    if (config->pin_type == BMI2_INT1)
    {
        assert(config->int_latch == BMI2_INT_LATCH);
        assert(config->pin_cfg[0].input_en == BMI2_INT_INPUT_DISABLE);
        assert(config->pin_cfg[0].lvl == BMI2_INT_ACTIVE_LOW);
        assert(config->pin_cfg[0].od == BMI2_INT_OPEN_DRAIN);
        assert(config->pin_cfg[0].output_en == BMI2_INT_OUTPUT_ENABLE);
        dev->int_pin_enabled = true;
        return BMI2_OK;
    }
    assert(config->pin_type == BMI2_INT_NONE);
    dev->int_pin_enabled = false;
    return BMI2_OK;
}

int8_t bmi2_get_int_status(uint16_t *status, bmi270_handle_t dev)
{
    assert(status != NULL && dev == &s_device && dev->attached);
    *status = dev->int_status;
    dev->int_status = 0;
    dev->pin_level = 1;
    return BMI2_OK;
}

int8_t bmi270_map_feat_int(const struct bmi2_sens_int_config *config, uint8_t n, bmi270_handle_t dev)
{
    assert(dev == &s_device && dev->attached && config != NULL && n == 1);
    assert(config[0].type == BMI2_WRIST_WEAR_WAKE_UP);
    if (config[0].hw_int_pin == BMI2_INT1)
    {
        dev->feat_mapped = true;
    }
    else
    {
        assert(config[0].hw_int_pin == BMI2_INT_NONE);
        dev->feat_mapped = false;
    }
    return BMI2_OK;
}

int8_t bmi2_set_adv_power_save(uint8_t enable, bmi270_handle_t dev)
{
    assert(dev == &s_device && dev->attached);
    assert(enable == BMI2_ENABLE || enable == BMI2_DISABLE);
    dev->adv_power_save = enable;
    return BMI2_OK;
}

int gpio_get_level(gpio_num_t pin)
{
    assert(pin == GPIO_NUM_2);
    return s_device.pin_level;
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

    s_device.fail = false;
    assert(ops->set_enabled(false) == ESP_OK);
    s_device.pin_level = 1;
    s_device.int_status = 0;
    s_device.adv_power_save = BMI2_DISABLE;
    assert(ops->set_wrist_wake(true) == ESP_OK);
    assert(ops->set_wrist_wake(true) == ESP_OK);
    assert(s_device.wrist_armed && s_device.low_power_config);
    assert(s_device.int_pin_enabled && s_device.feat_mapped);
    assert(s_device.adv_power_save == BMI2_ENABLE);

    assert(ops->take_wrist_wake(NULL) == ESP_ERR_INVALID_ARG);
    bool raised = true;
    assert(ops->take_wrist_wake(&raised) == ESP_OK && !raised);
    s_device.pin_level = 0;
    s_device.int_status = 0x04;
    raised = true;
    assert(ops->take_wrist_wake(&raised) == ESP_OK && !raised);
    s_device.pin_level = 0;
    s_device.int_status = 0x04 | BMI270_WRIST_WAKE_UP_STATUS_MASK;
    raised = false;
    assert(ops->take_wrist_wake(&raised) == ESP_OK && raised);
    assert(s_device.int_status == 0 && s_device.pin_level == 1);
    raised = true;
    assert(ops->take_wrist_wake(&raised) == ESP_OK && !raised);

    assert(ops->set_wrist_wake(false) == ESP_OK);
    assert(!s_device.wrist_armed);
    assert(ops->configure(100) == ESP_OK && ops->set_enabled(true) == ESP_OK);
    assert(ops->read(&sample) == ESP_OK && sample.data_ready && ops->get_data_ready());
}

void mosaico_imu_assert_released(void)
{
    assert(!s_device.attached && !s_device.enabled && !s_device.wrist_armed);
}
