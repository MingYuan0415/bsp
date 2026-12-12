#include "board_init.h"
#include "board_input_common.h"

esp_err_t board_input_init(void)
{
    return board_input_start();
}

esp_err_t board_input_read_power(bool *active)
{
    /* K1 grounds PWR_ON. T2 then turns off and R29 pulls PWR_KEY high. */
    *active = gpio_get_level(BOARD_POWER_KEY_GPIO) != 0;
    return ESP_OK;
}
