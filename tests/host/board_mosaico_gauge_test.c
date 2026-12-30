#include <assert.h>

#include "board_gauge.h"
#include "freertos/task.h"

static bool s_bus;
static bool s_device;
static esp_err_t s_probe;
static esp_err_t s_register;
static esp_err_t s_remove;
static const uint8_t s_commands[] = {0x0a, 0x08, 0x2c, 0x0c};
static unsigned s_reads;
static unsigned s_timeout;
static uint16_t s_replies[4];
static unsigned s_writes;
static unsigned s_confirm_reads;
static unsigned s_delays;
static esp_err_t s_write_err;
static esp_err_t s_confirm_err;
static uint16_t s_gauging;
static bool s_bad_echo;
static bool s_bad_len;
static bool s_bad_sum;
static bool s_metric_mode;
static uint8_t s_metric_cmd;
static uint16_t s_metric_reply;
static unsigned s_metric_reads;
static bool s_metric_timeout;

void vTaskDelay(TickType_t ticks)
{
    assert(ticks >= pdMS_TO_TICKS(4U) && s_writes == 1 && s_write_err == ESP_OK);
    ++s_delays;
}

esp_err_t i2c_master_transmit(i2c_master_dev_handle_t device, const uint8_t *out, size_t out_size, int timeout_ms)
{
    assert(s_device && device == &s_device && timeout_ms > 0);
    assert(s_reads == 4 && s_writes == 0 && s_delays == 0);
    assert(out_size == 3 && out[0] == 0x3e && out[1] == 0x56 && out[2] == 0x00);
    ++s_writes;
    return s_write_err;
}

esp_err_t i2c_master_probe(i2c_master_bus_handle_t bus, uint16_t address, int timeout_ms)
{
    assert(bus == &s_bus && address == 0x55 && timeout_ms > 0);
    return s_probe;
}

esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t *config,
                                    i2c_master_dev_handle_t *out)
{
    assert(s_probe == ESP_OK && !s_device && bus == &s_bus);
    assert(config->dev_addr_length == I2C_ADDR_BIT_LEN_7);
    assert(config->device_address == 0x55 && config->scl_speed_hz == 400000);
    if (s_register == ESP_OK)
    {
        s_device = true;
        *out = &s_device;
    }
    return s_register;
}

esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t device)
{
    assert(s_device && device == &s_device);
    s_device = s_remove != ESP_OK;
    return s_remove;
}

esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t device,
                                      const uint8_t *out, size_t out_size,
                                      uint8_t *in, size_t in_size, int timeout_ms)
{
    assert(s_device && device == &s_device && timeout_ms > 0);
    if (s_metric_mode)
    {
        assert(out_size == 1 && in_size == 2 && out[0] == s_metric_cmd && s_writes == 0);
        ++s_metric_reads;
        if (s_metric_timeout)
        {
            s_metric_timeout = false;
            return ESP_ERR_TIMEOUT;
        }
        in[0] = (uint8_t)s_metric_reply;
        in[1] = (uint8_t)(s_metric_reply >> 8);
        return ESP_OK;
    }
    if (in_size == 36)
    {
        assert(out_size == 1 && out[0] == 0x3e && s_writes == 1 && s_delays == 1);
        ++s_confirm_reads;
        if (s_confirm_err != ESP_OK)
        {
            return s_confirm_err;
        }
        in[0] = 0x56;
        in[1] = s_bad_echo ? 0x55 : 0x00;
        in[2] = (uint8_t)s_gauging;
        in[3] = (uint8_t)(s_gauging >> 8);
        /* Bytes past the status word are outside the checksum. */
        for (unsigned i = 4; i < 34; ++i)
        {
            in[i] = (uint8_t)i;
        }
        in[34] = (uint8_t)(0xffU - (in[0] + in[1] + in[2] + in[3]));
        if (s_bad_sum)
        {
            in[34] ^= 0xffU;
        }
        in[35] = s_bad_len ? 5 : 6;
        return ESP_OK;
    }
    assert(out_size == 1 && in_size == 2 && s_reads < sizeof(s_commands));
    assert(out[0] == s_commands[s_reads]);
    uint16_t word = s_replies[s_reads++];
    if (s_reads == s_timeout)
    {
        return ESP_ERR_TIMEOUT;
    }
    in[0] = (uint8_t)word;
    in[1] = (uint8_t)(word >> 8);
    return ESP_OK;
}

static bsp_power_info_t _sample(uint16_t status, uint16_t mv, uint16_t soc,
                                int16_t ma, esp_err_t expected)
{
    s_reads = 0;
    s_writes = 0;
    s_confirm_reads = 0;
    s_delays = 0;
    s_replies[0] = status;
    s_replies[1] = mv;
    s_replies[2] = soc;
    s_replies[3] = (uint16_t)ma;
    bsp_power_info_t info = {.battery_percent = 98, .battery_voltage_mv = 4030, .is_charging = true};
    assert(board_gauge_read(&info) == expected);
    if (expected != ESP_OK || !(status & 8U))
    {
        assert(info.battery_percent == -1 && info.battery_voltage_mv == 0);
        assert(!info.is_charging && !info.is_discharging);
        assert(!info.battery_current_valid && info.battery_current_ma == 0);
    }
    else
    {
        assert(s_reads == 4 && info.battery_voltage_mv == mv && info.battery_percent == soc);
        assert(info.battery_current_valid && info.battery_current_ma == ma);
    }
    return info;
}

static void _metric_case(bsp_gauge_metric_t metric, uint8_t cmd, uint16_t word,
                         esp_err_t expected, int32_t expected_value)
{
    int32_t value = 123456789;
    s_metric_cmd = cmd;
    s_metric_reply = word;
    s_metric_reads = 0;
    s_writes = 0;
    s_metric_timeout = false;
    assert(board_gauge_read_metric(metric, &value) == expected);
    assert(s_metric_reads == 1 && s_writes == 0);
    assert(value == (expected == ESP_OK ? expected_value : 123456789));
}

int main(void)
{
    int32_t detached_value = 77;
    assert(board_gauge_read_metric(BSP_GAUGE_CYCLES, &detached_value) == ESP_ERR_NOT_FOUND);
    assert(detached_value == 77 && s_metric_reads == 0);
    assert(board_gauge_read(NULL) == ESP_ERR_INVALID_ARG);
    _sample(8, 4100, 93, 77, ESP_ERR_NOT_FOUND);
    s_probe = ESP_ERR_NOT_FOUND;
    assert(board_gauge_init(&s_bus) == ESP_ERR_NOT_FOUND);
    s_probe = ESP_OK;
    s_register = ESP_ERR_NO_MEM;
    assert(board_gauge_init(&s_bus) == ESP_ERR_NO_MEM);
    s_register = ESP_OK;
    assert(board_gauge_init(&s_bus) == ESP_OK);
    assert(board_gauge_init(&s_bus) == ESP_ERR_INVALID_STATE);

    _sample(0, 0, 0, 0, ESP_OK);
    assert(s_reads == 1);
    bsp_power_info_t info = _sample(0x0008, 3790, 36, 204, ESP_OK);
    assert(info.is_charging && !info.is_discharging);
    info = _sample(0x0009, 3278, 0, -129, ESP_OK);
    assert(!info.is_charging && info.is_discharging);
    info = _sample(0x0208, 4200, 100, 12, ESP_OK);
    assert(!info.is_charging && !info.is_discharging && info.battery_full);
    _sample(8, 0, 0, 0, ESP_ERR_INVALID_RESPONSE);
    _sample(8, UINT16_MAX, 0, 0, ESP_ERR_INVALID_RESPONSE);
    _sample(8, 3750, 101, 0, ESP_ERR_INVALID_RESPONSE);

    for (s_timeout = 1; s_timeout <= 4; ++s_timeout)
    {
        _sample(8, 3800, 45, 32, ESP_ERR_TIMEOUT);
        assert(s_reads == s_timeout);
    }

    s_timeout = 0;

    const struct
    {
        uint16_t status;
        uint16_t gauging;
        int16_t ma;
        bool confirm;
        bool charging;
    } cases[] =
    {
        {0x5028, 0x8000, 7, true, true},
        {0x5028, 0x8040, 7, true, false},
        {0x0008, 0x8040, 0, false, false},
        {0x0008, 0x8000, -7, false, false},
        {0x0009, 0x8000, 7, false, false},
        {0x0208, 0x8040, 7, false, false},
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        s_gauging = cases[i].gauging;
        info = _sample(cases[i].status, 3800, 100, cases[i].ma, ESP_OK);
        assert(s_writes == (cases[i].confirm ? 1U : 0U));
        assert(s_confirm_reads == s_writes && s_delays == s_writes);
        assert(info.is_charging == cases[i].charging && !info.is_discharging);
    }

    s_gauging = 0;
    s_write_err = ESP_ERR_TIMEOUT;
    _sample(8, 3800, 45, 7, ESP_ERR_TIMEOUT);
    assert(s_writes == 1 && s_confirm_reads == 0 && s_delays == 0);
    s_write_err = ESP_OK;
    s_confirm_err = ESP_ERR_TIMEOUT;
    _sample(8, 3800, 45, 7, ESP_ERR_TIMEOUT);
    assert(s_writes == 1 && s_confirm_reads == 1 && s_delays == 1);
    s_confirm_err = ESP_OK;
    s_bad_echo = true;
    _sample(8, 3800, 45, 7, ESP_ERR_INVALID_RESPONSE);
    s_bad_echo = false;
    s_bad_len = true;
    _sample(8, 3800, 45, 7, ESP_ERR_INVALID_RESPONSE);
    s_bad_len = false;
    s_bad_sum = true;
    _sample(8, 3800, 45, 7, ESP_ERR_INVALID_RESPONSE);
    s_bad_sum = false;
    bsp_power_info_t recovered = _sample(8, 3800, 45, 7, ESP_OK);
    assert(recovered.is_charging && !recovered.is_discharging);

    s_metric_mode = true;
    static const struct
    {
        bsp_gauge_metric_t metric;
        uint8_t cmd;
        uint16_t word;
        esp_err_t err;
        int32_t expected;
    } metric_cases[] =
    {
        {BSP_GAUGE_REMAINING_MAH, 0x10, 0, ESP_OK, 0},
        {BSP_GAUGE_REMAINING_MAH, 0x10, 65534, ESP_OK, 65534},
        {BSP_GAUGE_REMAINING_MAH, 0x10, 0xffff, ESP_ERR_INVALID_RESPONSE, 0},
        {BSP_GAUGE_FULL_MAH, 0x12, 5000, ESP_OK, 5000},
        {BSP_GAUGE_FULL_MAH, 0x12, 0, ESP_ERR_INVALID_RESPONSE, 0},
        {BSP_GAUGE_FULL_MAH, 0x12, 0xffff, ESP_ERR_INVALID_RESPONSE, 0},
        {BSP_GAUGE_AVERAGE_MA, 0x14, (uint16_t) -1, ESP_OK, -1},
        {BSP_GAUGE_AVERAGE_MA, 0x14, 0, ESP_OK, 0},
        {BSP_GAUGE_AVERAGE_MA, 0x14, 0xffff, ESP_OK, -1},
        {BSP_GAUGE_EMPTY_MIN, 0x16, 0, ESP_OK, 0},
        {BSP_GAUGE_EMPTY_MIN, 0x16, 0xffff, ESP_ERR_INVALID_RESPONSE, 0},
        {BSP_GAUGE_FULL_MIN, 0x18, 120, ESP_OK, 120},
        {BSP_GAUGE_FULL_MIN, 0x18, 0xffff, ESP_ERR_INVALID_RESPONSE, 0},
        {BSP_GAUGE_AVERAGE_MW, 0x24, (uint16_t) -1, ESP_OK, -1},
        {BSP_GAUGE_AVERAGE_MW, 0x24, (uint16_t) -3000, ESP_OK, -3000},
        {BSP_GAUGE_INTERNAL_DECIC, 0x28, 2982, ESP_OK, 251},
        {BSP_GAUGE_INTERNAL_DECIC, 0x28, 2700, ESP_OK, -32},
        {BSP_GAUGE_INTERNAL_DECIC, 0x28, 0, ESP_ERR_INVALID_RESPONSE, 0},
        {BSP_GAUGE_INTERNAL_DECIC, 0x28, 0xffff, ESP_ERR_INVALID_RESPONSE, 0},
        {BSP_GAUGE_CYCLES, 0x2a, 0xffff, ESP_OK, 65535},
        {BSP_GAUGE_HEALTH_PERCENT, 0x2e, 0, ESP_OK, 0},
        {BSP_GAUGE_HEALTH_PERCENT, 0x2e, 100, ESP_OK, 100},
        {BSP_GAUGE_HEALTH_PERCENT, 0x2e, 101, ESP_ERR_INVALID_RESPONSE, 0},
        {BSP_GAUGE_DESIGN_MAH, 0x3c, 4500, ESP_OK, 4500},
        {BSP_GAUGE_DESIGN_MAH, 0x3c, 0, ESP_ERR_INVALID_RESPONSE, 0},
        {BSP_GAUGE_DESIGN_MAH, 0x3c, 0xffff, ESP_ERR_INVALID_RESPONSE, 0},
    };
    for (unsigned i = 0; i < sizeof(metric_cases) / sizeof(metric_cases[0]); ++i)
    {
        _metric_case(metric_cases[i].metric, metric_cases[i].cmd, metric_cases[i].word,
                     metric_cases[i].err, metric_cases[i].expected);
    }
    int32_t value = 42;
    s_metric_cmd = 0x10;
    s_metric_reply = 321;
    s_metric_reads = 0;
    s_metric_timeout = true;
    assert(board_gauge_read_metric(BSP_GAUGE_REMAINING_MAH, &value) == ESP_ERR_TIMEOUT);
    assert(value == 42 && s_metric_reads == 1);
    assert(board_gauge_read_metric(BSP_GAUGE_REMAINING_MAH, &value) == ESP_OK);
    assert(value == 321 && s_metric_reads == 2 && s_writes == 0);

    s_metric_reads = 0;
    assert(board_gauge_read_metric(BSP_GAUGE_REMAINING_MAH, NULL) == ESP_ERR_INVALID_ARG);
    assert(board_gauge_read_metric(BSP_GAUGE_COUNT, &value) == ESP_ERR_INVALID_ARG);
    assert(board_gauge_read_metric((bsp_gauge_metric_t) -1, &value) == ESP_ERR_INVALID_ARG);
    assert(s_metric_reads == 0 && value == 321);
    s_metric_mode = false;

    s_remove = ESP_FAIL;
    assert(board_gauge_deinit() == ESP_FAIL && s_device);
    s_remove = ESP_OK;
    assert(board_gauge_deinit() == ESP_OK && !s_device);
    assert(board_gauge_deinit() == ESP_OK);
    _sample(8, 3800, 45, 32, ESP_ERR_NOT_FOUND);
    assert(board_gauge_read_metric(BSP_GAUGE_CYCLES, &value) == ESP_ERR_NOT_FOUND);
    assert(value == 321);
    return 0;
}
