#include "board_gauge.h"

/* TI SLUUBD4A, standard commands and BatteryStatus (sections 2.6-2.8, 2.21).
 * Read words directly so a failed transfer never becomes a valid zero. */
#define BQ_ADDRESS 0x55U
#define BQ_VOLTAGE 0x08U
#define BQ_BATTERY_STATUS 0x0aU
#define BQ_CURRENT 0x0cU
#define BQ_STATE_OF_CHARGE 0x2cU
#define BQ_DSG (1U << 0)
#define BQ_BATTPRES (1U << 3)
#define BQ_FC (1U << 9)
#define BQ_TIMEOUT_MS 50

static i2c_master_dev_handle_t s_gauge;

esp_err_t board_gauge_init(i2c_master_bus_handle_t bus)
{
    if (s_gauge != NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t result = i2c_master_probe(bus, BQ_ADDRESS, BQ_TIMEOUT_MS);
    if (result != ESP_OK)
    {
        return result;
    }
    const i2c_device_config_t config =
    {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BQ_ADDRESS,
        .scl_speed_hz = 400000,
    };
    return i2c_master_bus_add_device(bus, &config, &s_gauge);
}

esp_err_t board_gauge_deinit(void)
{
    if (!s_gauge)
    {
        return ESP_OK;
    }
    esp_err_t result = i2c_master_bus_rm_device(s_gauge);
    if (result == ESP_OK)
    {
        s_gauge = NULL;
    }
    return result;
}

static esp_err_t _gauge_word(uint8_t command, uint16_t *value)
{
    uint8_t data[2];
    esp_err_t result = i2c_master_transmit_receive(s_gauge, &command, 1,
        data, sizeof(data), BQ_TIMEOUT_MS);
    if (result == ESP_OK)
    {
        *value = (uint16_t)data[0] | (uint16_t)data[1] << 8;
    }
    return result;
}

esp_err_t board_gauge_read(bsp_power_info_t *info)
{
    if (info == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    *info = (bsp_power_info_t)
    {
        .battery_percent = -1
    };
    if (!s_gauge)
    {
        return ESP_ERR_NOT_FOUND;
    }

    uint16_t status;
    esp_err_t result = _gauge_word(BQ_BATTERY_STATUS, &status);
    if (result != ESP_OK || !(status & BQ_BATTPRES))
    {
        return result;
    }
    uint16_t mv, soc, current;
    result = _gauge_word(BQ_VOLTAGE, &mv);
    if (result == ESP_OK)
    {
        result = _gauge_word(BQ_STATE_OF_CHARGE, &soc);
    }
    if (result == ESP_OK)
    {
        result = _gauge_word(BQ_CURRENT, &current);
    }
    if (result != ESP_OK)
    {
        return result;
    }
    if (soc > 100U || mv == 0U || mv == UINT16_MAX)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }
    info->battery_voltage_mv = mv;
    info->battery_percent = (int8_t)soc;
    info->is_charging = !(status & (BQ_DSG | BQ_FC)) && (int16_t)current > 0;
    info->is_discharging = (status & BQ_DSG) && (int16_t)current < 0;
    return ESP_OK;
}
