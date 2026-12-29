#include <assert.h>
#include <math.h>
#include <string.h>

#include "board_init.h"
#include "board_gauge.h"
#include "driver/gpio.h"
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
static bool s_fail_start;
static bool s_fail_create_led;
static bool s_gauge;

esp_err_t bsp_hal_register_imu(const bsp_imu_ops_t *ops)
{
    s_imu = *ops;
    return ESP_OK;
}

esp_err_t bsp_hal_register_power(const bsp_power_ops_t *ops)
{
    s_power = *ops;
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

esp_err_t board_gauge_read(bsp_power_info_t *info)
{
    *info = (bsp_power_info_t)
    {
        .battery_percent = s_gauge ? 35 : -1
    };
    return s_gauge ? ESP_OK : ESP_ERR_NOT_FOUND;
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

bool tud_mounted(void)
{
    assert(s_usb);
    return true;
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
    assert(config->mode == GPIO_MODE_OUTPUT);
    assert(config->pin_bit_mask == (1ULL << 8) ||
           (s_v10 && config->pin_bit_mask == (1ULL << 3)));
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
    assert(s_level[8] == 1 && s_timers[0].delay_us == 180000);
    if (s_v10)
    {
        assert(s_level[3] == 0 && s_timers[1].delay_us == 750000);
    }
    s_timers[0].config.callback(s_timers[0].config.arg);
    assert(s_level[8] == 0);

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
    assert(s_level[8] == 0 && (!s_v10 || s_level[3] == 1));
    s_fail_start = false;
    s_power.diagnostics(true, true, true, fields, valid);
    s_power.diagnostics(false, true, true, fields, valid);
    assert(!valid[0] && !valid[1]);
    assert(!s_timers[0].delay_us && !s_timers[1].delay_us);
    assert(s_level[8] == 0 && (!s_v10 || s_level[3] == 1));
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

    mosaico_magnet_fail_sleep(0);
    s_power.diagnostics(false, true, true, fields, valid);
    mosaico_magnet_assert_running(0);
    assert(!valid[0] && !valid[1]);
}

static void _test_board(bool v10, bool missing)
{
    s_v10 = v10;
    s_no_devices = missing;
    s_usb = false;
    bsp_capabilities_t caps = 0;
    const board_revision_t *revision = board_revision_lookup(v10 ? 0x0100 : 0x0102);
    assert(board_sensors_init(revision, &s_mock_bus, &caps) == ESP_OK);
    bsp_capabilities_t expected = BSP_CAPABILITY_POWER | BSP_CAPABILITY_MOTOR;
    if (v10)
    {
        expected |= BSP_CAPABILITY_STATUS_LED;
    }
    assert(s_power.is_available() && s_power.has_status_led == v10);
    assert(s_power.poll_irq == NULL);
    bsp_power_info_t info;
    if (missing)
    {
        assert(s_power.get_info(&info) == ESP_ERR_NOT_FOUND && info.battery_percent == -1);
    }
    else
    {
        expected |= BSP_CAPABILITY_IMU | BSP_CAPABILITY_MAGNETOMETER;
        assert(s_power.get_info(&info) == ESP_OK && !info.is_vbus_connected);
        s_usb = true;
        assert(s_power.get_info(&info) == ESP_OK && info.is_vbus_connected);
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
    mosaico_magnet_assert_released();
    mosaico_imu_assert_released();
}

int main(void)
{
    s_v10 = true;
    s_fail_create_led = true;
    bsp_capabilities_t caps = 0;
    assert(board_sensors_init(board_revision_lookup(0x0100), &s_mock_bus, &caps) == ESP_ERR_NO_MEM);
    assert(board_sensors_deinit() == ESP_OK && !s_timers[0].config.callback);
    s_fail_create_led = false;
    _test_board(true, false);
    _test_board(false, false);
    _test_board(false, true);
    return 0;
}
