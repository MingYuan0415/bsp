#define DBG_TAG "mosaico_sensors"
#include "mt_log.h"

#include "board_init.h"
#include "bmi270_api.h"
#include "bmm150_common.h"
#include "board_gauge.h"
#include "tusb.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <math.h>
#include <string.h>

#define BOARD_MOTOR_GPIO GPIO_NUM_8
#define BOARD_IMU_ADDRESS 0x69U
#define BOARD_MOTOR_PULSE_US 180000U
#define BOARD_LED_PULSE_US 750000U

typedef struct board_magnetometer
{
    struct bmm150_dev device;
    bool available;
    bool running;
} board_magnetometer_t;

static board_magnetometer_t s_magnets[2];
static bmi270_handle_t s_imu;
static uint32_t s_sequence;
static bool s_imu_enabled;
static bool s_data_ready;

typedef struct board_output
{
    int pin;
    unsigned active_level;
    uint32_t pulse_us;
    esp_timer_handle_t timer;
} board_output_t;

static board_output_t s_motor =
{
    .pin = BOARD_MOTOR_GPIO,
    .active_level = 1,
    .pulse_us = BOARD_MOTOR_PULSE_US,
};
static board_output_t s_led =
{
    .pin = -1,
    .active_level = 0,
    .pulse_us = BOARD_LED_PULSE_US,
};

static bool _imu_available(void)
{
    return s_imu != NULL;
}

static esp_err_t _imu_configure(uint32_t rate)
{
    if (!s_imu || rate != 100U)
    {
        return ESP_ERR_NOT_SUPPORTED;
    }
    struct bmi2_sens_config config[2] = {{.type = BMI2_ACCEL}, {.type = BMI2_GYRO}};
    if (bmi2_get_sensor_config(config, 2, s_imu) != BMI2_OK)
    {
        return ESP_FAIL;
    }
    config[0].cfg.acc.odr = BMI2_ACC_ODR_100HZ;
    config[0].cfg.acc.range = BMI2_ACC_RANGE_4G;
    config[0].cfg.acc.bwp = BMI2_ACC_NORMAL_AVG4;
    config[0].cfg.acc.filter_perf = BMI2_PERF_OPT_MODE;
    config[1].cfg.gyr.odr = BMI2_GYR_ODR_100HZ;
    config[1].cfg.gyr.range = BMI2_GYR_RANGE_2000;
    config[1].cfg.gyr.bwp = BMI2_GYR_NORMAL_MODE;
    config[1].cfg.gyr.noise_perf = BMI2_POWER_OPT_MODE;
    config[1].cfg.gyr.filter_perf = BMI2_PERF_OPT_MODE;
    return bmi2_set_sensor_config(config, 2, s_imu) == BMI2_OK ? ESP_OK : ESP_FAIL;
}

static esp_err_t _imu_enable(bool enabled)
{
    if (s_imu_enabled == enabled)
    {
        return ESP_OK;
    }
    uint8_t sensors[] = {BMI2_ACCEL, BMI2_GYRO};
    const int8_t status = enabled ? bmi2_sensor_enable(sensors, 2, s_imu) :
                          bmi2_sensor_disable(sensors, 2, s_imu);
    if (status != BMI2_OK)
    {
        return ESP_FAIL;
    }
    s_imu_enabled = enabled;
    s_data_ready = false;
    return ESP_OK;
}

static esp_err_t _imu_read(bsp_imu_sample_t *sample)
{
    if (!sample)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_imu_enabled)
    {
        return ESP_ERR_INVALID_STATE;
    }
    struct bmi2_sens_data data = {0};
    uint8_t bytes[2];
    s_data_ready = false;
    if (bmi2_get_sensor_data(&data, s_imu) != BMI2_OK ||
            bmi2_get_regs(BMI2_TEMPERATURE_0_ADDR, bytes, sizeof(bytes), s_imu) != BMI2_OK)
    {
        return ESP_FAIL;
    }
    const int16_t raw_temp = (int16_t)((uint16_t)bytes[1] << 8 | bytes[0]);
    const float g = 4.0f * 9.80665f / 32768.0f;
    const float dps = 2000.0f / 32768.0f;
    const uint8_t ready = BMI2_DRDY_GYR_MASK | BMI2_DRDY_ACC_MASK;
    s_data_ready = (data.status & ready) == ready;
    *sample = (bsp_imu_sample_t)
    {
        .timestamp_us = esp_timer_get_time(),
        .sequence = ++s_sequence,
        .accel_mps2 = {data.acc.x * g, data.acc.y * g, data.acc.z * g},
        .gyro_dps = {data.gyr.x * dps, data.gyr.y * dps, data.gyr.z * dps},
        .temperature_c = raw_temp == INT16_MIN ? NAN : 23.0f + raw_temp / 512.0f,
        .sensor_timestamp = data.sens_time,
        .status0 = data.status,
        .data_ready = s_data_ready,
    };
    return ESP_OK;
}

static bool _imu_data_ready(void)
{
    return s_data_ready;
}

static esp_err_t _imu_interrupt(bool *active)
{
    /* GPIO2 is shared by all three sensors and cannot identify an IMU edge. */
    return active == NULL ? ESP_ERR_INVALID_ARG : ESP_ERR_NOT_SUPPORTED;
}

static bool _power_available(void)
{
    /* Hardware shutdown and diagnostics remain usable without a gauge. */
    return s_motor.timer != NULL;
}

static esp_err_t _power_info(bsp_power_info_t *info)
{
    esp_err_t result = board_gauge_read(info);
    if (result == ESP_OK)
    {
        /* An enumerated host is positive evidence. The gauge alone cannot
         * distinguish a full battery on a wall charger from an idle cell. */
        info->is_vbus_connected = tud_inited() && tud_mounted();
    }
    return result;
}

static esp_err_t _power_off(void)
{
    esp_err_t result = gpio_set_level(BOARD_SHUTDOWN_GPIO, 0);
    if (result != ESP_OK)
    {
        return result;
    }
    vTaskDelay(pdMS_TO_TICKS(500));
    /* If external power kept us running, release SAM8108 and report it. */
    gpio_set_level(BOARD_SHUTDOWN_GPIO, 1);
    return ESP_ERR_INVALID_STATE;
}

static void _output_off(void *arg)
{
    const board_output_t *output = arg;
    gpio_set_level(output->pin, !output->active_level);
}

static esp_err_t _output_init(board_output_t *output)
{
    const gpio_config_t pin =
    {
        .mode = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << output->pin,
    };
    const esp_timer_create_args_t timer =
    {
        .callback = _output_off,
        .arg = output,
        .name = "board_pulse",
    };
    esp_err_t result = gpio_set_level(output->pin, !output->active_level);
    if (result == ESP_OK)
    {
        result = gpio_config(&pin);
    }
    if (result == ESP_OK)
    {
        result = esp_timer_create(&timer, &output->timer);
    }
    return result;
}

static esp_err_t _output_stop(board_output_t *output)
{
    esp_err_t result = esp_timer_stop_blocking(output->timer, portMAX_DELAY);
    _output_off(output);
    return result;
}

static void _output_test(board_output_t *output, bool active, bool pulse)
{
    if (!output->timer || (active && !pulse))
    {
        return;
    }
    if (_output_stop(output) == ESP_OK && active)
    {
        if (gpio_set_level(output->pin, output->active_level) != ESP_OK ||
                esp_timer_start_once(output->timer, output->pulse_us) != ESP_OK)
        {
            _output_off(output);
        }
    }
}

static esp_err_t _output_deinit(board_output_t *output)
{
    if (!output->timer)
    {
        return ESP_OK;
    }
    esp_err_t result = _output_stop(output);
    if (result == ESP_OK)
    {
        result = esp_timer_delete(output->timer);
        if (result == ESP_OK)
        {
            output->timer = NULL;
        }
    }
    return result;
}

static void _magnetometer_init(board_magnetometer_t *mag, i2c_master_bus_handle_t bus,
                               uint8_t address)
{
    struct bmm150_settings settings =
    {
        .pwr_mode = BMM150_POWERMODE_SLEEP,
        .preset_mode = BMM150_PRESETMODE_REGULAR,
    };
    struct bmm150_dev *dev = &mag->device;
    mag->available = i2c_master_probe(bus, address, 50) == ESP_OK &&
                     bmm150_interface_init_from_master_bus(dev, bus, address, 400000) == ESP_OK &&
                     bmm150_init(dev) == BMM150_OK &&
                     bmm150_set_op_mode(&settings, dev) == BMM150_OK &&
                     bmm150_set_presetmode(&settings, dev) == BMM150_OK;
    if (mag->available)
    {
        /* Keep regular repetitions, but give a 100 ms poll two conversion
         * periods. The regular preset itself sets a nominal 10 Hz rate. */
        settings.data_rate = BMM150_DATA_RATE_20HZ;
        mag->available = bmm150_set_sensor_settings(BMM150_SEL_DATA_RATE, &settings, dev) ==
                         BMM150_OK;
    }
}

static esp_err_t _magnetometer_sleep(board_magnetometer_t *mag)
{
    if (mag->running)
    {
        /* Page exit and power suspension each send a single stop request.
         * Recover a transient I2C failure before the worker goes idle. */
        struct bmm150_settings settings = {.pwr_mode = BMM150_POWERMODE_SLEEP};
        if (bmm150_set_op_mode(&settings, &mag->device) != BMM150_OK &&
                bmm150_set_op_mode(&settings, &mag->device) != BMM150_OK)
        {
            return ESP_FAIL;
        }
        mag->running = false;
    }
    return ESP_OK;
}

static void _power_diagnostics(bool active, bool motor, bool led,
                               float field_ut[2][3], bool valid[2])
{
    /* One worker iteration can carry both requests. Let each pulse expire
     * independently, including when another request arrives meanwhile. */
    _output_test(&s_motor, active, motor);
    _output_test(&s_led, active, led);
    for (unsigned i = 0; i < 2; ++i)
    {
        board_magnetometer_t *mag = &s_magnets[i];
        valid[i] = false;
        if (!mag->available)
        {
            continue;
        }
        if (!active)
        {
            if (_magnetometer_sleep(mag) != ESP_OK)
            {
                LOG_W("BMM150[%u] sleep failed", i);
            }
            continue;
        }
        if (!mag->running)
        {
            struct bmm150_settings settings = {.pwr_mode = BMM150_POWERMODE_NORMAL};
            mag->running = bmm150_set_op_mode(&settings, &mag->device) == BMM150_OK;
            continue;
        }
        /* The interrupt pin is shared. Check each device on every poll so
         * a stopped converter cannot keep publishing an old bearing. */
        uint8_t status = 0;
        if (bmm150_get_regs(BMM150_REG_DATA_READY_STATUS, &status, 1, &mag->device) != BMM150_OK ||
                !(status & BMM150_DRDY_STATUS_MSK))
        {
            continue;
        }
        struct bmm150_mag_data data;
        if (bmm150_read_mag_data(&data, &mag->device) == BMM150_OK &&
                fabsf(data.x) <= 1300.0f && fabsf(data.y) <= 1300.0f &&
                fabsf(data.z) <= 2500.0f &&
                (data.x != 0.0f || data.y != 0.0f || data.z != 0.0f))
        {
            field_ut[i][0] = data.x;
            field_ut[i][1] = data.y;
            field_ut[i][2] = data.z;
            valid[i] = true;
        }
    }
}

esp_err_t board_sensors_init(const board_revision_t *revision, i2c_master_bus_handle_t bus,
                             bsp_capabilities_t *capabilities)
{
    s_led.pin = revision->status_led;
    esp_err_t result = _output_init(&s_motor);
    if (result != ESP_OK)
    {
        return result;
    }
    *capabilities |= BSP_CAPABILITY_MOTOR;
    if (s_led.pin >= 0)
    {
        result = _output_init(&s_led);
        if (result != ESP_OK)
        {
            return result;
        }
        *capabilities |= BSP_CAPABILITY_STATUS_LED;
    }
    const bool gauge_ready = board_gauge_init(bus) == ESP_OK;
    _magnetometer_init(&s_magnets[0], bus, 0x11U);
    _magnetometer_init(&s_magnets[1], bus, 0x12U);
    if (s_magnets[0].available || s_magnets[1].available)
    {
        *capabilities |= BSP_CAPABILITY_MAGNETOMETER;
    }
    const bsp_power_ops_t power =
    {
        .is_available = _power_available,
        .get_info = _power_info,
        .power_off = _power_off,
        .diagnostics = _power_diagnostics,
        .has_status_led = s_led.timer != NULL,
    };
    result = bsp_hal_register_power(&power);
    if (result != ESP_OK)
    {
        return result;
    }
    *capabilities |= BSP_CAPABILITY_POWER;
    if (i2c_master_probe(bus, BOARD_IMU_ADDRESS, 50) == ESP_OK &&
            bmi270_sensor_create_from_master_bus_with_address(bus, BOARD_IMU_ADDRESS, &s_imu,
                    bmi270_config_file, BMI2_GYRO_CROSS_SENS_ENABLE | BMI2_CRT_RTOSK_ENABLE) == ESP_OK)
    {
        const bsp_imu_ops_t imu =
        {
            .is_available = _imu_available,
            .configure = _imu_configure,
            .read = _imu_read,
            .set_enabled = _imu_enable,
            .get_data_ready = _imu_data_ready,
            .get_interrupt_level = _imu_interrupt,
        };
        result = bsp_hal_register_imu(&imu);
        if (result == ESP_OK)
        {
            *capabilities |= BSP_CAPABILITY_IMU;
        }
    }
    LOG_I("BQ27220=%d BMI270=%d BMM150=%d/%d LED=%d", gauge_ready,
          !!(*capabilities & BSP_CAPABILITY_IMU), s_magnets[0].available,
          s_magnets[1].available, s_led.pin);
    return result;
}

esp_err_t board_sensors_deinit(void)
{
    esp_err_t motor = _output_deinit(&s_motor);
    esp_err_t led = _output_deinit(&s_led);
    if (motor != ESP_OK || led != ESP_OK)
    {
        return motor != ESP_OK ? motor : led;
    }
    if (s_imu && (_imu_enable(false) != ESP_OK || bmi270_sensor_del(&s_imu) != ESP_OK))
    {
        return ESP_FAIL;
    }
    s_sequence = 0;
    for (int i = 1; i >= 0; --i)
    {
        board_magnetometer_t *mag = &s_magnets[i];
        if (_magnetometer_sleep(mag) != ESP_OK ||
                (mag->device.intf_ptr && bmm150_interface_deinit_device(&mag->device) != ESP_OK))
        {
            return ESP_FAIL;
        }
        memset(mag, 0, sizeof(*mag));
    }
    return board_gauge_deinit();
}
