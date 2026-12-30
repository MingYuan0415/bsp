/**
 * @brief  Board power management via AXP2101 PMU
 * @note   Adapted from reference project; maps mt_axp2101_power_info_t to
 *         bsp_power_info_t for the board-level operation table.
 */

#define DBG_TAG "board_power"
#include "board_power.h"

#include <math.h>

#include "esp_err.h"
#include "mt_axp2101.h"
#include "mt_log.h"

static mt_axp2101_t         *s_pmu      = NULL;
static bool                  s_profile_applied = false;

static bsp_charge_phase_t _board_power_charge_phase(mt_axp2101_charger_status_t status)
{
    switch (status)
    {
    case MT_AXP2101_CHARGER_TRI_STATE:
        return BSP_CHARGE_TRICKLE;
    case MT_AXP2101_CHARGER_PRE_STATE:
        return BSP_CHARGE_PRECHARGE;
    case MT_AXP2101_CHARGER_CC_STATE:
        return BSP_CHARGE_CONSTANT_CURRENT;
    case MT_AXP2101_CHARGER_CV_STATE:
        return BSP_CHARGE_CONSTANT_VOLTAGE;
    case MT_AXP2101_CHARGER_DONE_STATE:
        return BSP_CHARGE_COMPLETE;
    case MT_AXP2101_CHARGER_STOP_STATE:
        return BSP_CHARGE_STOPPED;
    default:
        return BSP_CHARGE_UNKNOWN;
    }
}

static bool _board_power_temperature_decic(float temperature_c, int16_t *decic)
{
    *decic = 0;
    if (!isfinite(temperature_c) || temperature_c < -50.0f || temperature_c > 150.0f)
    {
        return false;
    }

    float scaled = temperature_c * 10.0f;
    *decic = (int16_t)(scaled >= 0.0f ? scaled + 0.5f : scaled - 0.5f);
    return true;
}

bool board_power_is_available(void)
{
    return (s_pmu != NULL) && mt_axp2101_is_ready(s_pmu);
}

bool board_power_has_resources(void)
{
    return s_pmu != NULL;
}

esp_err_t board_power_get_info(bsp_power_info_t *info)
{
    if (!info)
    {
        return ESP_ERR_INVALID_ARG;
    }

    if (!board_power_is_available())
    {
        return ESP_ERR_NOT_SUPPORTED;
    }

    mt_axp2101_power_info_t axp_info = {0};
    esp_err_t result = mt_axp2101_get_power_info(s_pmu, &axp_info);
    if (result != ESP_OK)
    {
        return result;
    }

    info->battery_voltage_mv = axp_info.battery_voltage_mv;
    info->battery_percent    = axp_info.battery_percent;
    info->is_charging        = axp_info.is_charging;
    info->is_vbus_connected  = axp_info.is_vbus_connected;
    info->is_discharging     = axp_info.is_discharging;
    info->is_standby         = axp_info.is_standby;
    info->is_vbus_good       = axp_info.is_vbus_good;
    info->vbus_voltage_mv    = axp_info.vbus_voltage_mv;
    info->system_voltage_mv  = axp_info.system_voltage_mv;
    info->battery_current_ma = 0;
    info->battery_current_valid = false;
    info->pmu_present = true;
    info->charge_phase = _board_power_charge_phase(axp_info.charger_status);
    info->battery_full = axp_info.battery_percent >= 0 && !axp_info.is_discharging &&
                         (axp_info.charger_status == MT_AXP2101_CHARGER_DONE_STATE);
    info->pmu_temperature_valid = _board_power_temperature_decic(axp_info.chip_temperature_c,
        &info->pmu_temperature_decic);

    return result;
}

esp_err_t board_power_init(i2c_master_bus_handle_t i2c_bus)
{
    esp_err_t result = ESP_ERR_INVALID_ARG;
    if (!i2c_bus)
    {
        return result;
    }

    if (s_pmu != NULL && !mt_axp2101_is_ready(s_pmu))
    {
        esp_err_t cleanup_ret = mt_axp2101_destroy(s_pmu);
        if (cleanup_ret != ESP_OK)
        {
            return cleanup_ret;
        }
        s_pmu = NULL;
        s_profile_applied = false;
    }
    if (s_pmu != NULL && s_profile_applied)
    {
        return ESP_OK;
    }

    result = ESP_OK;
    if (s_pmu == NULL)
    {
        result = mt_axp2101_create(i2c_bus, &s_pmu);
        if (result != ESP_OK)
        {
            return result;
        }
    }

    if (!s_profile_applied)
    {
        mt_axp2101_profile_t profile;
        board_power_profile_init_default(&profile);
        result = mt_axp2101_apply_profile(s_pmu, &profile);
        if (result != ESP_OK)
        {
            esp_err_t destroy_ret = mt_axp2101_destroy(s_pmu);
            if (destroy_ret == ESP_OK)
            {
                s_pmu = NULL;
            }
            s_profile_applied = false;
            return result;
        }
        s_profile_applied = true;

        esp_err_t off_result = mt_axp2101_configure_power_off(s_pmu);
        if (off_result != ESP_OK)
        {
            LOG_W("configure 10s long press power off failed: %d", off_result);
        }
    }

    return result;
}

esp_err_t board_power_off(void)
{
    if (s_pmu == NULL || !mt_axp2101_is_ready(s_pmu))
    {
        return ESP_ERR_INVALID_STATE;
    }
    return mt_axp2101_power_off(s_pmu);
}

esp_err_t board_power_deinit(void)
{
    if (s_pmu == NULL)
    {
        return ESP_OK;
    }

    esp_err_t result = mt_axp2101_destroy(s_pmu);
    if (result == ESP_OK)
    {
        s_pmu = NULL;
        s_profile_applied = false;
    }
    return result;
}

esp_err_t board_power_apply_profile(const mt_axp2101_profile_t *profile)
{
    if (s_pmu == NULL || !mt_axp2101_is_ready(s_pmu))
    {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t result = mt_axp2101_apply_profile(s_pmu, profile);
    if (result == ESP_OK)
    {
        s_profile_applied = true;
    }
    return result;
}

esp_err_t board_power_get_rail_info(mt_axp2101_rail_t rail,
                                    mt_axp2101_rail_info_t *info)
{
    if (s_pmu == NULL || !mt_axp2101_is_ready(s_pmu))
    {
        return ESP_ERR_INVALID_STATE;
    }
    return mt_axp2101_get_rail_info(s_pmu, rail, info);
}

esp_err_t board_power_get_irq_status(uint32_t *status)
{
    if (s_pmu == NULL || !mt_axp2101_is_ready(s_pmu))
    {
        return ESP_ERR_INVALID_STATE;
    }
    return mt_axp2101_get_irq_status(s_pmu, status);
}

esp_err_t board_power_clear_irq_status(void)
{
    if (s_pmu == NULL || !mt_axp2101_is_ready(s_pmu))
    {
        return ESP_ERR_INVALID_STATE;
    }
    return mt_axp2101_clear_irq_status(s_pmu);
}

esp_err_t board_power_set_irq_mask(uint32_t mask)
{
    if (s_pmu == NULL || !mt_axp2101_is_ready(s_pmu))
    {
        return ESP_ERR_INVALID_STATE;
    }
    return mt_axp2101_set_irq_mask(s_pmu, mask);
}

mt_axp2101_t *board_power_get_pmu(void)
{
    return s_pmu;
}
