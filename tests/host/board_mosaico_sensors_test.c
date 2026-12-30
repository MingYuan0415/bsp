#include <assert.h>
#include <math.h>
#include <string.h>

#include "board_init.h"
#include "board_gauge.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "mosaico_motion.h"
#include "tusb.h"

struct fake_timer
{
    esp_timer_create_args_t config;
    uint64_t delay_us;
};

static struct fake_timer s_timers[2];
static bsp_power_ops_t s_power;
static bsp_imu_ops_t s_imu;
static unsigned s_level[64];
static bool s_v10;
static bool s_mock_bus;
static bool s_no_devices;
static bool s_usb;
static bool s_detached;
static bool s_fail_start;
static bool s_fail_create_led;
static bool s_gauge;
static bool s_power_registered;
static bool s_fail_gauge_config;
static unsigned s_gauge_config_calls;
static struct
{
    bool timer;
    bool channel;
    bool paused;
    uint32_t duty;
    uint32_t pending_duty;
    bool duty_pending;
    unsigned stop_level;
    bool stopped;
} s_ledc;

esp_err_t ledc_timer_config(const ledc_timer_config_t *timer)
{
    assert(timer != NULL);
    assert(timer->speed_mode == LEDC_LOW_SPEED_MODE);
    assert(timer->timer_num == LEDC_TIMER_0);
    assert(timer->duty_resolution == LEDC_TIMER_10_BIT);
    assert(timer->freq_hz == 5000 && timer->clk_cfg == LEDC_AUTO_CLK);
    if (timer->deconfigure)
    {
        assert(s_ledc.timer && s_ledc.paused);
        s_ledc.timer = false;
        s_ledc.paused = false;
    }
    else
    {
        assert(!s_ledc.timer);
        s_ledc.timer = true;
        s_ledc.paused = false;
    }
    return ESP_OK;
}

esp_err_t ledc_channel_config(const ledc_channel_config_t *channel)
{
    assert(channel != NULL);
    assert(channel->gpio_num == 8 && channel->speed_mode == LEDC_LOW_SPEED_MODE);
    assert(channel->channel == LEDC_CHANNEL_0 && channel->timer_sel == LEDC_TIMER_0);
    assert(s_ledc.timer);
    if (channel->deconfigure)
    {
        assert(s_ledc.channel);
        s_ledc.channel = false;
    }
    else
    {
        assert(!s_ledc.channel);
        s_ledc.channel = true;
        s_ledc.duty = 0;
        s_ledc.pending_duty = 0;
        s_ledc.duty_pending = false;
        s_ledc.stopped = false;
    }
    return ESP_OK;
}

esp_err_t ledc_timer_pause(int mode, int timer)
{
    assert(mode == LEDC_LOW_SPEED_MODE && timer == LEDC_TIMER_0);
    assert(s_ledc.timer && !s_ledc.paused);
    s_ledc.paused = true;
    return ESP_OK;
}

esp_err_t ledc_set_duty(int mode, int channel, uint32_t duty)
{
    assert(mode == LEDC_LOW_SPEED_MODE && channel == LEDC_CHANNEL_0);
    assert(s_ledc.timer && s_ledc.channel && !s_ledc.paused);
    assert(duty <= 1023U);
    s_ledc.pending_duty = duty;
    s_ledc.duty_pending = true;
    return ESP_OK;
}

esp_err_t ledc_update_duty(int mode, int channel)
{
    assert(mode == LEDC_LOW_SPEED_MODE && channel == LEDC_CHANNEL_0);
    assert(s_ledc.timer && s_ledc.channel && !s_ledc.paused && s_ledc.duty_pending);
    s_ledc.duty = s_ledc.pending_duty;
    s_ledc.duty_pending = false;
    s_ledc.stopped = false;
    return ESP_OK;
}

esp_err_t ledc_stop(int mode, int channel, int level)
{
    assert(mode == LEDC_LOW_SPEED_MODE && channel == LEDC_CHANNEL_0);
    assert(s_ledc.timer && s_ledc.channel);
    assert(level == 0);
    s_ledc.duty = 0;
    s_ledc.pending_duty = 0;
    s_ledc.duty_pending = false;
    s_ledc.stop_level = (unsigned)level;
    s_ledc.stopped = true;
    return ESP_OK;
}

esp_err_t bsp_hal_register_imu(const bsp_imu_ops_t *ops)
{
    s_imu = *ops;
    return ESP_OK;
}

esp_err_t bsp_hal_register_power(const bsp_power_ops_t *ops)
{
    s_power = *ops;
    s_power_registered = true;
    return ESP_OK;
}

esp_err_t i2c_master_probe(i2c_master_bus_handle_t bus, uint16_t address, int timeout_ms)
{
    assert(bus == &s_mock_bus && timeout_ms > 0);
    assert(address == 0x11 || address == 0x12 || address == 0x69);
    return s_no_devices ? ESP_ERR_NOT_FOUND : ESP_OK;
}

esp_err_t board_gauge_init(i2c_master_bus_handle_t bus)
{
    assert(!s_gauge && bus == &s_mock_bus);
    s_gauge = !s_no_devices;
    return s_gauge ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t board_gauge_configure_capacity(void)
{
    assert(s_gauge && !s_power_registered);
    ++s_gauge_config_calls;
    return s_fail_gauge_config ? ESP_ERR_TIMEOUT : ESP_OK;
}

esp_err_t board_gauge_read(bsp_power_info_t *info)
{
    *info = (bsp_power_info_t)
    {
        .battery_percent = s_gauge ? 35 : -1
    };
    return s_gauge ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t board_gauge_read_metric(bsp_gauge_metric_t metric, int32_t *value)
{
    assert(s_gauge && metric == BSP_GAUGE_CYCLES);
    *value = 23;
    return ESP_OK;
}

esp_err_t board_gauge_deinit(void)
{
    s_gauge = false;
    return ESP_OK;
}

bool tud_inited(void)
{
    return s_usb;
}

bool tud_disconnect(void)
{
    assert(s_usb && !s_detached);
    s_detached = true;
    return true;
}

bool tud_connect(void)
{
    assert(s_usb && s_detached);
    s_detached = false;
    return true;
}

bool tud_cdc_n_connected(uint8_t itf)
{
    assert(itf == 0);
    return tud_mounted();
}

bool tud_mounted(void)
{
    assert(s_usb);
    return !s_detached;
}

int64_t esp_timer_get_time(void)
{
    return 987654;
}

esp_err_t esp_timer_create(const esp_timer_create_args_t *cfg, esp_timer_handle_t *timer)
{
    struct fake_timer *slot = s_timers[0].config.callback ? &s_timers[1] : &s_timers[0];
    assert(slot == &s_timers[0] || s_v10);
    assert(slot->config.callback == NULL && cfg->callback != NULL);
    if (s_fail_create_led && slot == &s_timers[1])
    {
        return ESP_ERR_NO_MEM;
    }
    slot->config = *cfg;
    *timer = slot;
    return ESP_OK;
}

esp_err_t esp_timer_stop_blocking(esp_timer_handle_t timer, uint32_t timeout_ticks)
{
    assert(timer->config.callback && timeout_ticks == portMAX_DELAY);
    timer->delay_us = 0;
    return ESP_OK;
}

esp_err_t esp_timer_start_once(esp_timer_handle_t timer, uint64_t delay_us)
{
    assert(timer->config.callback && !timer->delay_us);
    if (s_fail_start)
    {
        return ESP_FAIL;
    }
    timer->delay_us = delay_us;
    return ESP_OK;
}

esp_err_t esp_timer_delete(esp_timer_handle_t timer)
{
    assert(timer->config.callback && !timer->delay_us);
    memset(timer, 0, sizeof(*timer));
    return ESP_OK;
}

int gpio_config(const gpio_config_t *config)
{
    if (config->pin_bit_mask == (1ULL << GPIO_NUM_2))
    {
        assert(config->mode == GPIO_MODE_INPUT);
        assert(config->pull_up_en == GPIO_PULLUP_ENABLE);
        assert(config->pull_down_en == GPIO_PULLDOWN_DISABLE);
        assert(config->intr_type == GPIO_INTR_DISABLE);
    }
    else
    {
        assert(config->mode == GPIO_MODE_OUTPUT);
        assert(config->pin_bit_mask == (1ULL << 8) ||
               (s_v10 && config->pin_bit_mask == (1ULL << 3)));
    }
    return ESP_OK;
}

int gpio_set_level(gpio_num_t pin, unsigned level)
{
    assert(pin == 8 || pin == 57 || (s_v10 && pin == 3));
    s_level[pin] = level;
    return ESP_OK;
}

void vTaskDelay(TickType_t ticks)
{
    assert(s_level[57] == 0 && ticks == pdMS_TO_TICKS(500));
}

static void _test_motor(void)
{
    assert(s_power.motor_pulse != NULL);
    assert(s_ledc.channel && !s_ledc.paused && !s_ledc.stopped);
    assert(!s_timers[0].delay_us);

    assert(s_power.motor_pulse(50, 100) == ESP_OK);
    assert(s_ledc.duty == 512 && !s_ledc.duty_pending && !s_ledc.stopped);
    assert(s_timers[0].delay_us == 100000);

    assert(s_power.motor_pulse(100, 180) == ESP_OK);
    assert(s_ledc.duty == 1023 && !s_ledc.stopped);
    assert(s_timers[0].delay_us == 180000);

    s_timers[0].delay_us = 0;
    s_timers[0].config.callback(s_timers[0].config.arg);
    assert(s_ledc.duty == 0 && s_ledc.stopped && s_ledc.stop_level == 0);

    assert(s_power.motor_pulse(50, 100) == ESP_OK);
    assert(s_ledc.duty == 512 && s_timers[0].delay_us == 100000);
    assert(s_power.motor_pulse(0, 0) == ESP_OK);
    assert(s_ledc.duty == 0 && s_ledc.stopped && !s_timers[0].delay_us);

    assert(s_power.motor_pulse(50, 100) == ESP_OK);
    assert(s_power.motor_pulse(101, 100) == ESP_ERR_INVALID_ARG);
    assert(s_power.motor_pulse(50, 181) == ESP_ERR_INVALID_ARG);
    assert(s_power.motor_pulse(50, 0) == ESP_ERR_INVALID_ARG);
    assert(s_power.motor_pulse(0, 10) == ESP_ERR_INVALID_ARG);
    assert(s_ledc.duty == 512 && s_timers[0].delay_us == 100000);

    s_fail_start = true;
    assert(s_power.motor_pulse(50, 100) == ESP_FAIL);
    s_fail_start = false;
    assert(s_ledc.duty == 0 && s_ledc.stopped && s_ledc.stop_level == 0);
    assert(!s_timers[0].delay_us);

    float fields[2][3] = {0};
    bool valid[2] = {true, true};
    assert(s_power.motor_pulse(50, 100) == ESP_OK);
    s_power.diagnostics(true, false, false, fields, valid);
    s_power.diagnostics(false, false, false, fields, valid);
    assert(s_ledc.duty == 512 && !s_ledc.stopped);
    assert(s_timers[0].delay_us == 100000);

    s_power.diagnostics(true, true, false, fields, valid);
    assert(s_ledc.duty == 1023 && !s_ledc.stopped);
    assert(s_timers[0].delay_us == 180000);
    s_power.diagnostics(false, false, false, fields, valid);
    assert(s_ledc.duty == 0 && s_ledc.stopped && !s_timers[0].delay_us);
}

static void _magnet_raw_axes(unsigned index, uint8_t x_lsb, uint8_t x_msb,
                             uint8_t y_lsb, uint8_t y_msb,
                             uint8_t z_lsb, uint8_t z_msb)
{
    const uint8_t raw[8] =
    {
        x_lsb, x_msb, y_lsb, y_msb, z_lsb, z_msb, 0, 0
    };
    mosaico_magnet_raw(index, raw);
}

static void _test_diagnostics(void)
{
    float fields[2][3] = {0};
    bool valid[2] = {true, true};
    mosaico_magnet_assert_running(0);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(!valid[0] && !valid[1]);
    mosaico_magnet_assert_running(3);

    mosaico_magnet_sample(0, -45, 0, 12, false);
    mosaico_magnet_sample(1, 22, 9, -6, false);
    s_power.diagnostics(true, true, true, fields, valid);
    assert(valid[0] && valid[1]);
    assert(fields[0][0] == -45 && fields[0][1] == 0 && fields[0][2] == 12);
    assert(fields[1][0] == 22 && fields[1][1] == 9 && fields[1][2] == -6);
    assert(s_ledc.duty == 1023 && !s_ledc.stopped && s_timers[0].delay_us == 180000);
    if (s_v10)
    {
        assert(s_level[3] == 0 && s_timers[1].delay_us == 750000);
    }
    s_timers[0].config.callback(s_timers[0].config.arg);
    assert(s_ledc.duty == 0 && s_ledc.stopped && s_ledc.stop_level == 0);

    mosaico_magnet_sample(1, 1, NAN, 1, false);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(valid[0] && !valid[1]);
    mosaico_magnet_sample(0, 0, 0, 0, false);
    mosaico_magnet_sample(1, 1, 2, 3, true);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(!valid[0] && !valid[1]);

    if (s_v10)
    {
        assert(s_level[3] == 0 && s_timers[1].delay_us == 750000);
        s_timers[1].config.callback(s_timers[1].config.arg);
        assert(s_level[3] == 1);
    }
    s_fail_start = true;
    s_power.diagnostics(true, true, true, fields, valid);
    assert(s_ledc.duty == 0 && (!s_v10 || s_level[3] == 1));
    s_fail_start = false;
    s_power.diagnostics(true, true, true, fields, valid);
    s_power.diagnostics(false, true, true, fields, valid);
    assert(!valid[0] && !valid[1]);
    assert(!s_timers[0].delay_us && !s_timers[1].delay_us);
    assert(!s_ledc.duty && (!s_v10 || s_level[3] == 1));
    mosaico_magnet_assert_running(0);

    mosaico_magnet_ready(1, false);
    mosaico_magnet_sample(0, 3, 4, 5, false);
    mosaico_magnet_sample(1, 6, 7, 8, false);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(!valid[1]);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(valid[0] && !valid[1]);
    assert(fields[0][0] == 3 && fields[0][1] == 4 && fields[0][2] == 5);
    mosaico_magnet_ready(1, true);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(valid[0] && valid[1]);
    assert(fields[1][0] == 6 && fields[1][1] == 7 && fields[1][2] == 8);
    mosaico_magnet_ready(0, false);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(!valid[0] && valid[1]);
    mosaico_magnet_ready(1, false);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(!valid[0] && !valid[1]);
    mosaico_magnet_ready(0, true);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(valid[0] && !valid[1]);
    mosaico_magnet_ready(1, true);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(valid[0] && valid[1]);

    mosaico_magnet_sample(0, 1300, -1300, 2500, false);
    mosaico_magnet_sample(1, -1300, 1300, -2500, false);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(valid[0] && valid[1]);
    assert(fields[0][0] == 1300 && fields[0][1] == -1300 && fields[0][2] == 2500);
    assert(fields[1][0] == -1300 && fields[1][1] == 1300 && fields[1][2] == -2500);

    mosaico_magnet_sample(0, 1301, 0, 0, false);
    mosaico_magnet_sample(1, 0, -1300, -2500, false);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(!valid[0] && valid[1]);
    mosaico_magnet_sample(0, 1300, 0, 2500, false);
    mosaico_magnet_sample(1, 0, -1301, 0, false);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(valid[0] && !valid[1]);
    mosaico_magnet_sample(0, 0, 0, 2501, false);
    mosaico_magnet_sample(1, 0, 0, -2501, false);
    s_power.diagnostics(true, false, false, fields, valid);
    assert(!valid[0] && !valid[1]);

    const uint8_t zero_raw[8] = {0};
    mosaico_magnet_sample(0, -45, 0, 12, false);
    mosaico_magnet_sample(1, 22, 9, -6, false);
    mosaico_magnet_raw(0, zero_raw);
    mosaico_magnet_raw(1, zero_raw);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x00);
    assert(valid[0] && valid[1]);
    assert(fields[0][0] == -45 && fields[0][1] == 0 && fields[0][2] == 12);
    assert(fields[1][0] == 22 && fields[1][1] == 9 && fields[1][2] == -6);

    for (unsigned axis = 0; axis < 3; ++axis)
    {
        uint8_t raw[8] = {0};
        raw[axis * 2] = 0x01;
        raw[axis * 2 + 1] = 0x80;
        mosaico_magnet_raw(0, raw);
        mosaico_magnet_raw(1, zero_raw);
        assert(s_power.diagnostics(true, false, false, fields, valid) == 0x01);
        assert(!valid[0] && valid[1]);
        assert(fields[1][0] == 22 && fields[1][1] == 9 && fields[1][2] == -6);
        mosaico_magnet_raw(0, zero_raw);
        mosaico_magnet_raw(1, raw);
        assert(s_power.diagnostics(true, false, false, fields, valid) == 0x02);
        assert(valid[0] && !valid[1]);
        assert(fields[0][0] == -45 && fields[0][1] == 0 && fields[0][2] == 12);
    }

    _magnet_raw_axes(0, 0x07, 0x80, 0x07, 0x80, 0x01, 0x80);
    mosaico_magnet_raw(1, zero_raw);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x01);
    assert(!valid[0] && valid[1]);

    _magnet_raw_axes(0, 0x01, 0x80, 0, 0, 0, 0);
    _magnet_raw_axes(1, 0, 0, 0, 0, 0x01, 0x80);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x03);
    assert(!valid[0] && !valid[1]);

    mosaico_magnet_raw(0, zero_raw);
    mosaico_magnet_raw(1, zero_raw);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x00);
    assert(valid[0] && valid[1]);
    assert(fields[0][0] == -45 && fields[0][1] == 0 && fields[0][2] == 12);
    assert(fields[1][0] == 22 && fields[1][1] == 9 && fields[1][2] == -6);

    _magnet_raw_axes(0, 0x07, 0, 0x07, 0, 0x01, 0);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x00);
    assert(valid[0] && valid[1]);

    _magnet_raw_axes(0, 0x08, 0x80, 0x08, 0x80, 0x02, 0x80);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x00);
    assert(valid[0] && valid[1]);

    _magnet_raw_axes(0, 0xF8, 0x7F, 0xF8, 0x7F, 0xFE, 0x7F);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x00);
    assert(valid[0] && valid[1]);

    _magnet_raw_axes(0, 0x01, 0x80, 0, 0, 0, 0);
    mosaico_magnet_ready(0, false);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x00);
    assert(!valid[0] && valid[1]);
    mosaico_magnet_ready(0, true);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x01);
    assert(!valid[0] && valid[1]);
    mosaico_magnet_raw(0, zero_raw);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x00);
    assert(valid[0] && valid[1]);

    mosaico_magnet_fail_burst(0);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x00);
    assert(!valid[0] && valid[1]);
    assert(fields[1][0] == 22 && fields[1][1] == 9 && fields[1][2] == -6);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x00);
    assert(valid[0] && valid[1]);
    assert(fields[0][0] == -45 && fields[0][1] == 0 && fields[0][2] == 12);
    mosaico_magnet_fail_burst(1);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x00);
    assert(valid[0] && !valid[1]);
    assert(s_power.diagnostics(true, false, false, fields, valid) == 0x00);
    assert(valid[0] && valid[1]);

    mosaico_magnet_fail_sleep(0);
    s_power.diagnostics(false, true, true, fields, valid);
    mosaico_magnet_assert_running(0);
    assert(!valid[0] && !valid[1]);
}

static void _test_board(bool v10, bool missing, bool fail_gauge_config)
{
    s_v10 = v10;
    s_no_devices = missing;
    s_usb = false;
    s_power_registered = false;
    s_fail_gauge_config = fail_gauge_config;
    s_gauge_config_calls = 0;
    bsp_capabilities_t caps = 0;
    const board_revision_t *revision = board_revision_lookup(v10 ? 0x0100 : 0x0102);
    assert(board_sensors_init(revision, &s_mock_bus, &caps) == ESP_OK);
    assert(s_gauge_config_calls == (missing ? 0U : 1U));
    bsp_capabilities_t expected = BSP_CAPABILITY_POWER | BSP_CAPABILITY_MOTOR;
    if (v10)
    {
        expected |= BSP_CAPABILITY_STATUS_LED;
    }
    assert(s_power.is_available() && s_power.has_status_led == v10);
    assert(s_power.poll_irq == NULL);
    assert(s_ledc.timer && s_ledc.channel && !s_ledc.paused);
    _test_motor();
    bsp_power_info_t info;
    if (missing)
    {
        assert(s_power.read_gauge == NULL);
        assert(s_power.get_info(&info) == ESP_ERR_NOT_FOUND && info.battery_percent == -1);
    }
    else
    {
        expected |= BSP_CAPABILITY_IMU | BSP_CAPABILITY_MAGNETOMETER;
        int32_t cycles;
        assert(s_power.read_gauge && s_power.read_gauge(BSP_GAUGE_CYCLES, &cycles) == ESP_OK && cycles == 23);
        assert(s_power.gauge_design_mah == 65);
        assert(s_power.get_info(&info) == ESP_OK && !info.is_vbus_connected);
        assert(!s_power.console_active());
        s_usb = true;
        assert(s_power.get_info(&info) == ESP_OK && info.is_vbus_connected);
        assert(s_power.console_active());
        s_power.set_console_sleep(true);
        assert(!s_power.console_active());
        s_power.set_console_sleep(false);
        assert(s_power.console_active());
        _test_diagnostics();
        mosaico_test_imu(&s_imu);
        float fields[2][3];
        bool valid[2];
        s_power.diagnostics(true, false, false, fields, valid);
        mosaico_magnet_assert_running(3);
    }
    assert(caps == expected);
    assert(s_power.power_off() == ESP_ERR_INVALID_STATE && s_level[57] == 1);
    assert(board_sensors_deinit() == ESP_OK && !s_power.is_available() && !s_gauge);
    assert(!s_timers[0].config.callback && !s_timers[1].config.callback);
    assert(!s_ledc.timer && !s_ledc.channel && !s_ledc.paused);
    mosaico_magnet_assert_released();
    mosaico_imu_assert_released();
}

int main(void)
{
    s_v10 = true;
    s_fail_create_led = true;
    s_power_registered = false;
    s_gauge_config_calls = 0;
    bsp_capabilities_t caps = 0;
    assert(board_sensors_init(board_revision_lookup(0x0100), &s_mock_bus, &caps) == ESP_ERR_NO_MEM);
    assert(s_gauge_config_calls == 0);
    assert(board_sensors_deinit() == ESP_OK && !s_timers[0].config.callback);
    assert(!s_ledc.timer && !s_ledc.channel && !s_ledc.paused);
    s_fail_create_led = false;
    _test_board(true, false, false);
    _test_board(false, false, true);
    _test_board(false, true, false);
    return 0;
}
