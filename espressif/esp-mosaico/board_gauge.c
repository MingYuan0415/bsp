#include "board_gauge.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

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

#define BQ_MAC 0x3eU
#define BQ_GAUGING_STATUS 0x0056U
#define BQ_GAUGING_DSG (1U << 6)
#define BQ_MAC_WAIT_MS 4U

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

esp_err_t board_gauge_read_metric(bsp_gauge_metric_t metric, int32_t *value)
{
    /* SLUUBD4A, Table 2-1. A signed -1 is real data for both averages. */
    static const uint8_t commands[BSP_GAUGE_COUNT] =
    {
        [BSP_GAUGE_REMAINING_MAH] = 0x10,
        [BSP_GAUGE_FULL_MAH] = 0x12,
        [BSP_GAUGE_AVERAGE_MA] = 0x14,
        [BSP_GAUGE_EMPTY_MIN] = 0x16,
        [BSP_GAUGE_FULL_MIN] = 0x18,
        [BSP_GAUGE_AVERAGE_MW] = 0x24,
        [BSP_GAUGE_INTERNAL_DECIC] = 0x28,
        [BSP_GAUGE_CYCLES] = 0x2a,
        [BSP_GAUGE_HEALTH_PERCENT] = 0x2e,
        [BSP_GAUGE_DESIGN_MAH] = 0x3c,
    };
    if ((unsigned)metric >= BSP_GAUGE_COUNT || !value)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_gauge)
    {
        return ESP_ERR_NOT_FOUND;
    }
    uint16_t word;
    const esp_err_t result = _gauge_word(commands[metric], &word);
    if (result != ESP_OK)
    {
        return result;
    }
    int32_t reading = word;
    switch (metric)
    {
    case BSP_GAUGE_AVERAGE_MA:
    case BSP_GAUGE_AVERAGE_MW:
        reading = (int16_t)word;
        break;
    case BSP_GAUGE_INTERNAL_DECIC:
        if (word < 2232 || word > 4231)
        {
            return ESP_ERR_INVALID_RESPONSE;
        }
        reading = word - (word >= 2732 ? 2731 : 2732);
        break;
    case BSP_GAUGE_CYCLES:
        break;
    default:
        if (word == UINT16_MAX || (metric == BSP_GAUGE_HEALTH_PERCENT && word > 100) ||
                (!word && (metric == BSP_GAUGE_FULL_MAH || metric == BSP_GAUGE_DESIGN_MAH)))
        {
            return ESP_ERR_INVALID_RESPONSE;
        }
        break;
    }
    *value = reading;
    return ESP_OK;
}

/* BatteryStatus.DSG clears in relaxation too. GaugingStatus.DSG stays
 * set until the gauge enters charge mode (TI SLUUBD4A, sections 1.1.11 and
 * 2.2.18). Only the read-only subcommand is sent, with no data payload. */
static esp_err_t _gauge_charging(bool *charging)
{
    const uint8_t request[] = {BQ_MAC, (uint8_t)BQ_GAUGING_STATUS, BQ_GAUGING_STATUS >> 8};
    esp_err_t result = i2c_master_transmit(s_gauge, request, sizeof(request), BQ_TIMEOUT_MS);
    if (result != ESP_OK)
    {
        return result;
    }
    vTaskDelay(pdMS_TO_TICKS(BQ_MAC_WAIT_MS) + 1);

    /* 0x3e..0x61 holds the command echo, 32 data bytes, checksum and length.
     * A word reply includes only two data bytes in the checksum. */
    uint8_t reply[36];
    result = i2c_master_transmit_receive(s_gauge, request, 1, reply, sizeof(reply), BQ_TIMEOUT_MS);
    if (result != ESP_OK)
    {
        return result;
    }
    const uint8_t sum = reply[0] + reply[1] + reply[2] + reply[3] + reply[34];
    if (reply[0] != request[1] || reply[1] != request[2] || reply[35] != 6U || sum != UINT8_MAX)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }
    *charging = !(reply[2] & BQ_GAUGING_DSG);
    return ESP_OK;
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
    bool charging = false;
    if (!(status & (BQ_DSG | BQ_FC)) && (int16_t)current > 0)
    {
        result = _gauge_charging(&charging);
        if (result != ESP_OK)
        {
            return result;
        }
    }
    info->battery_voltage_mv = mv;
    info->battery_percent = (int8_t)soc;
    info->battery_full = (status & BQ_FC) && !(status & BQ_DSG);
    info->is_charging = charging;
    info->is_discharging = (status & BQ_DSG) && (int16_t)current < 0;
    info->battery_current_ma = (int16_t)current;
    info->battery_current_valid = true;
    return ESP_OK;
}
