#include <assert.h>

#include "board_gauge.h"

static bool s_bus;
static bool s_device;
static esp_err_t s_probe;
static esp_err_t s_register;
static esp_err_t s_remove;
static const uint8_t s_commands[] = {0x0a, 0x08, 0x2c, 0x0c};
static unsigned s_reads;
static unsigned s_timeout;
static uint16_t s_replies[4];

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
    }
    else
    {
        assert(s_reads == 4 && info.battery_voltage_mv == mv && info.battery_percent == soc);
    }
    return info;
}

int main(void)
{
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
    assert(!info.is_charging && !info.is_discharging);
    _sample(8, 0, 0, 0, ESP_ERR_INVALID_RESPONSE);
    _sample(8, UINT16_MAX, 0, 0, ESP_ERR_INVALID_RESPONSE);
    _sample(8, 3750, 101, 0, ESP_ERR_INVALID_RESPONSE);

    for (s_timeout = 1; s_timeout <= 4; ++s_timeout)
    {
        _sample(8, 3800, 45, 32, ESP_ERR_TIMEOUT);
        assert(s_reads == s_timeout);
    }
    s_remove = ESP_FAIL;
    assert(board_gauge_deinit() == ESP_FAIL && s_device);
    s_remove = ESP_OK;
    assert(board_gauge_deinit() == ESP_OK && !s_device);
    assert(board_gauge_deinit() == ESP_OK);
    _sample(8, 3800, 45, 32, ESP_ERR_NOT_FOUND);
    return 0;
}
