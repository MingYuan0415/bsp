#define DBG_TAG "mosaico_sensors"
#include "mt_log.h"

#include "board_init.h"
#include "bmi270_api.h"
#include "bmm150_common.h"
#include "board_gauge.h"
#include "tusb.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <math.h>
#include <string.h>

#define BOARD_MOTOR_GPIO GPIO_NUM_8
#define BOARD_IMU_ADDRESS 0x69U
#define BOARD_MOTOR_MAX_MS 180U
#define BOARD_MOTOR_MAX_DUTY 1023U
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
static bool s_wrist_enabled;
static bool s_data_ready;

typedef struct board_output
{
    int pin;
    unsigned active_level;
    uint32_t pulse_us;
    esp_timer_handle_t timer;
} board_output_t;

static esp_timer_handle_t s_motor;
static bool s_motor_test;
static bool s_motor_channel;
static bool s_motor_timer;
static const ledc_timer_config_t s_motor_timer_cfg =
{
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .timer_num = LEDC_TIMER_0,
    .duty_resolution = LEDC_TIMER_10_BIT,
    .freq_hz = 5000,
    .clk_cfg = LEDC_AUTO_CLK,
};
static const ledc_channel_config_t s_motor_channel_cfg =
{
    .gpio_num = BOARD_MOTOR_GPIO,
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .channel = LEDC_CHANNEL_0,
    .timer_sel = LEDC_TIMER_0,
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

/* The pinned component exports the matching disable function from
 * libbmi270_sensor but omits its prototype from bmi270_api.h. */
extern int8_t bmi270_sensor_disable(const uint8_t *sensors, uint8_t count,
                                    bmi270_handle_t dev);

static const uint8_t s_wrist_sensors[] = {BMI2_ACCEL, BMI2_WRIST_WEAR_WAKE_UP};

static esp_err_t _imu_disarm_wrist(void)
{
    const struct bmi2_sens_int_config map =
    {
        .type = BMI2_WRIST_WEAR_WAKE_UP,
        .hw_int_pin = BMI2_INT_NONE,
    };
    if (bmi270_map_feat_int(&map, 1, s_imu) != BMI2_OK ||
            bmi270_sensor_disable(s_wrist_sensors, 2, s_imu) != BMI2_OK ||
            _imu_configure(100U) != ESP_OK)
    {
        return ESP_FAIL;
    }
    s_wrist_enabled = false;
    return ESP_OK;
}

static esp_err_t _imu_set_wrist_wake(bool enabled)
{
    if (enabled == s_wrist_enabled)
    {
        return ESP_OK;
    }
    if (!s_imu || s_imu_enabled)
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (!enabled)
    {
        return _imu_disarm_wrist();
    }

    const struct bmi2_sens_int_config map =
    {
        .type = BMI2_WRIST_WEAR_WAKE_UP,
        .hw_int_pin = BMI2_INT1,
    };
    const gpio_config_t gpio =
    {
        .pin_bit_mask = 1ULL << BOARD_SENSOR_INT,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    const struct bmi2_int_pin_config pin =
    {
        .pin_type = BMI2_INT1,
        .int_latch = BMI2_INT_LATCH,
        .pin_cfg[0] = {
            .input_en = BMI2_INT_INPUT_DISABLE,
            .lvl = BMI2_INT_ACTIVE_LOW,
            .od = BMI2_INT_OPEN_DRAIN,
            .output_en = BMI2_INT_OUTPUT_ENABLE,
        },
    };
    struct bmi2_sens_config accel = {.type = BMI2_ACCEL};
    if (gpio_config(&gpio) != ESP_OK ||
            bmi2_get_sensor_config(&accel, 1, s_imu) != BMI2_OK)
    {
        return ESP_FAIL;
    }
    accel.cfg.acc.odr = BMI2_ACC_ODR_50HZ;
    accel.cfg.acc.bwp = BMI2_ACC_NORMAL_AVG4;
    accel.cfg.acc.filter_perf = BMI2_POWER_OPT_MODE;
    uint16_t stale;
    /* Resume retries cleanup if rollback of a partial arm fails. */
    s_wrist_enabled = true;
    if (bmi2_set_sensor_config(&accel, 1, s_imu) != BMI2_OK ||
            bmi2_set_int_pin_config(&pin, s_imu) != BMI2_OK ||
            bmi270_sensor_enable(s_wrist_sensors, 2, s_imu) != BMI2_OK ||
            bmi270_map_feat_int(&map, 1, s_imu) != BMI2_OK ||
            bmi2_set_adv_power_save(BMI2_ENABLE, s_imu) != BMI2_OK ||
            bmi2_get_int_status(&stale, s_imu) != BMI2_OK)
    {
        (void)_imu_disarm_wrist();
        return ESP_FAIL;
    }
    return ESP_OK;
}

static esp_err_t _imu_take_wrist_wake(bool *raised)
{
    if (raised == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    *raised = false;
    if (!s_wrist_enabled)
    {
        return ESP_ERR_INVALID_STATE;
    }
    /* The two BMM150s share the active-low wire. Only the BMI270's
     * latched wrist status is evidence of a raise. Reading it clears it. */
    if (gpio_get_level(BOARD_SENSOR_INT) == 0)
    {
        uint16_t status;
        if (bmi2_get_int_status(&status, s_imu) != BMI2_OK)
        {
            return ESP_FAIL;
        }
        *raised = (status & BMI270_WRIST_WAKE_UP_STATUS_MASK) != 0;
    }
    return ESP_OK;
}

static esp_err_t _imu_enable(bool enabled)
{
    if (enabled && s_wrist_enabled && _imu_set_wrist_wake(false) != ESP_OK)
    {
        return ESP_FAIL;
    }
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

static bool _console_active(void)
{
    return tud_inited() && tud_cdc_n_connected(0);
}

/* The S31 USB controller can retain a stale connection across light sleep.
 * A soft detach lets the host enumerate CDC again on wake. */
static void _set_console_sleep(bool sleep)
{
    if (!tud_inited())
    {
        return;
    }
    if (sleep)
    {
        tud_disconnect();
    }
    else
    {
        tud_connect();
    }
}

static bool _power_available(void)
{
    /* Hardware shutdown and diagnostics remain usable without a gauge. */
    return s_motor != NULL;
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

static void _motor_off(void *arg)
{
    (void)arg;
    ledc_stop(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
}

static esp_err_t _motor_init(void)
{
    const esp_timer_create_args_t timer =
    {
        .callback = _motor_off,
        .name = "motor_off",
    };
    esp_err_t result = ledc_timer_config(&s_motor_timer_cfg);
    if (result == ESP_OK)
    {
        s_motor_timer = true;
        result = ledc_channel_config(&s_motor_channel_cfg);
    }
    if (result == ESP_OK)
    {
        s_motor_channel = true;
        result = esp_timer_create(&timer, &s_motor);
    }
    return result;
}

static esp_err_t _motor_pulse(uint8_t duty_percent, uint16_t duration_ms)
{
    if (duty_percent > 100U || duration_ms > BOARD_MOTOR_MAX_MS ||
            (duty_percent == 0) != (duration_ms == 0))
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_motor)
    {
        return ESP_ERR_INVALID_STATE;
    }
    s_motor_test = false;
    esp_err_t result = esp_timer_stop_blocking(s_motor, portMAX_DELAY);
    if (result == ESP_OK && duty_percent)
    {
        const uint32_t duty = (duty_percent * BOARD_MOTOR_MAX_DUTY + 50U) / 100U;
        result = ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
        if (result == ESP_OK)
        {
            result = ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
        }
        if (result == ESP_OK)
        {
            result = esp_timer_start_once(s_motor, duration_ms * 1000U);
        }
    }
    if (!duty_percent || result != ESP_OK)
    {
        _motor_off(NULL);
    }
    return result;
}

static esp_err_t _motor_deinit(void)
{
    esp_err_t result = ESP_OK;
    if (s_motor)
    {
        result = _motor_pulse(0, 0);
        if (result == ESP_OK)
        {
            result = esp_timer_delete(s_motor);
            if (result == ESP_OK)
            {
                s_motor = NULL;
            }
        }
    }
    if (result == ESP_OK && s_motor_channel)
    {
        ledc_channel_config_t channel = s_motor_channel_cfg;
        channel.deconfigure = true;
        result = ledc_channel_config(&channel);
        s_motor_channel = result != ESP_OK;
    }
    if (result == ESP_OK && s_motor_timer)
    {
        ledc_timer_config_t timer = s_motor_timer_cfg;
        result = ledc_timer_pause(timer.speed_mode, timer.timer_num);
        if (result == ESP_OK)
        {
            timer.deconfigure = true;
            result = ledc_timer_config(&timer);
            s_motor_timer = result != ESP_OK;
        }
    }
    return result;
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

/* The signed 13-bit X/Y and 15-bit Z minimum codes all occupy bit 15
 * alone when left-aligned. Low flags are not part of the measurement.
 * Compensation would turn these sentinels into legitimate-looking zeros. */
static bool _magnetometer_overflow(const uint8_t raw[BMM150_LEN_XYZR_DATA])
{
    return (raw[1] == 0x80U && !(raw[0] & BMM150_DATA_X_MSK)) ||
           (raw[3] == 0x80U && !(raw[2] & BMM150_DATA_Y_MSK)) ||
           (raw[5] == 0x80U && !(raw[4] & BMM150_DATA_Z_MSK));
}

static uint8_t _power_diagnostics(bool active, bool motor, bool led,
                                  float field_ut[2][3], bool valid[2])
{
    /* One worker iteration can carry both requests. Let each pulse expire
     * independently, including when another request arrives meanwhile. */
    if (active && motor)
    {
        s_motor_test = _motor_pulse(100, BOARD_MOTOR_MAX_MS) == ESP_OK;
    }
    else if (!active && s_motor_test)
    {
        (void)_motor_pulse(0, 0);
    }
    _output_test(&s_led, active, led);
    uint8_t overflow_mask = 0;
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
                mag->device.intf_rslt != BMM150_INTF_RET_SUCCESS || !(status & BMM150_DRDY_STATUS_MSK))
        {
            continue;
        }
        /* The pinned get_regs stores bus failure in intf_rslt. Validate and
         * compensate the same burst so a new conversion cannot race the check. */
        uint8_t raw[BMM150_LEN_XYZR_DATA];
        if (bmm150_get_regs(BMM150_REG_DATA_X_LSB, raw, sizeof(raw), &mag->device) != BMM150_OK ||
                mag->device.intf_rslt != BMM150_INTF_RET_SUCCESS)
        {
            continue;
        }
        if (_magnetometer_overflow(raw))
        {
            overflow_mask |= 1U << i;
            continue;
        }
        struct bmm150_mag_data data;
        if (bmm150_aux_mag_data(raw, &data, &mag->device) == BMM150_OK &&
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
    return overflow_mask;
}

esp_err_t board_sensors_init(const board_revision_t *revision, i2c_master_bus_handle_t bus,
                             bsp_capabilities_t *capabilities)
{
    s_led.pin = revision->status_led;
    esp_err_t result = _motor_init();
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
    if (gauge_ready)
    {
        const esp_err_t capacity = board_gauge_configure_capacity();
        if (capacity != ESP_OK)
        {
            LOG_W("BQ27220 capacity check failed (%d), keeping live measurements", (int)capacity);
        }
    }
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
        .read_gauge = gauge_ready ? board_gauge_read_metric : NULL,
        .gauge_design_mah = BOARD_GAUGE_DESIGN_MAH,
        .power_off = _power_off,
        .diagnostics = _power_diagnostics,
        .motor_pulse = _motor_pulse,
        .console_active = _console_active,
        .set_console_sleep = _set_console_sleep,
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
            .set_wrist_wake = _imu_set_wrist_wake,
            .take_wrist_wake = _imu_take_wrist_wake,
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
    esp_err_t motor = _motor_deinit();
    esp_err_t led = _output_deinit(&s_led);
    if (motor != ESP_OK || led != ESP_OK)
    {
        return motor != ESP_OK ? motor : led;
    }
    if (s_imu && (_imu_set_wrist_wake(false) != ESP_OK ||
                  _imu_enable(false) != ESP_OK || bmi270_sensor_del(&s_imu) != ESP_OK))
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
