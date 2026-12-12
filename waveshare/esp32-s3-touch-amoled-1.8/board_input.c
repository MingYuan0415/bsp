#include "board_init.h"
#include "board_input_common.h"

esp_err_t board_input_init(board_tca9554_t *io_expander)
{
    if (io_expander == NULL || io_expander != board_get_tca9554())
    {
        return ESP_ERR_INVALID_ARG;
    }
    return board_input_start();
}

esp_err_t board_input_read_power(bool *active)
{
    uint8_t levels = 0;
    esp_err_t result = board_tca9554_read_inputs(board_get_tca9554(), &levels);
    if (result == ESP_OK)
    {
        *active = (levels & BOARD_EXIO_PIN_PWR_BUTTON) != 0;
    }
    return result;
}
