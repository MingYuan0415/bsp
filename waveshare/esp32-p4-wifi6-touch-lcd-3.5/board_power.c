/**
 * @brief  ESP32-P4 board power management via AXP2101 PMU
 * @note   The AXP IRQ is not routed to the P4; status bits are polled over I2C.
 *         The AXP2101 boot rails power the SoC, C6 and panel, so the profile
 *         only configures the charger, fuel gauge and IRQ mask.
 */

#include "board_power.h"

#include "esp_err.h"
#include "mt_axp2101.h"

void board_power_profile_init_default(mt_axp2101_profile_t *profile)
{
    if (profile == NULL)
    {
        return;
    }
    mt_axp2101_profile_init_default(profile);
    profile->apply_rails = false;
}

esp_err_t board_power_poll_irq(board_power_irq_snapshot_t *snapshot)
{
    if (snapshot == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    *snapshot = (board_power_irq_snapshot_t)
    {
        0
    };

    esp_err_t result = mt_axp2101_consume_irq(board_power_get_pmu(), true, &snapshot->status);
    snapshot->line_active = snapshot->status != 0U;
    return result;
}
