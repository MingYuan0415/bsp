/**
 * @brief  Board power management via AXP2101 PMU
 * @note   Adapted from reference project; maps mt_axp2101_power_info_t to
 *         bsp_power_info_t for the board-level operation table.
 */

#include "board_power.h"

#include "esp_err.h"
#include "mt_axp2101.h"

void board_power_profile_init_default(mt_axp2101_profile_t *profile)
{
    mt_axp2101_profile_init_default(profile);
}

esp_err_t board_power_poll_irq(board_tca9554_t *io_expander,
                               uint8_t irq_pin_mask,
                               board_power_irq_snapshot_t *snapshot)
{
    if (io_expander == NULL || snapshot == NULL || irq_pin_mask == 0U ||
            (irq_pin_mask & (uint8_t)(irq_pin_mask - 1U)) != 0U)
    {
        return ESP_ERR_INVALID_ARG;
    }
    *snapshot = (board_power_irq_snapshot_t)
    {
        0
    };

    uint8_t level = 0U;
    esp_err_t result = board_tca9554_get_input_level(
                           io_expander, irq_pin_mask, &level);
    if (result != ESP_OK)
    {
        return result;
    }
    snapshot->line_active = (level & irq_pin_mask) == 0U;
    return mt_axp2101_consume_irq(board_power_get_pmu(), snapshot->line_active,
                                  &snapshot->status);
}
