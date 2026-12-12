#pragma once
#include "sd_pwr_ctrl.h"
#include "esp_err.h"
typedef struct
{
    int ldo_chan_id;
} sd_pwr_ctrl_ldo_config_t;
esp_err_t sd_pwr_ctrl_new_on_chip_ldo(const sd_pwr_ctrl_ldo_config_t *config, sd_pwr_ctrl_handle_t *handle);
esp_err_t sd_pwr_ctrl_del_on_chip_ldo(sd_pwr_ctrl_handle_t handle);
