#ifndef __BSP_HOST_ESP_LDO_REGULATOR_H__
#define __BSP_HOST_ESP_LDO_REGULATOR_H__

#include "esp_err.h"

typedef void *esp_ldo_channel_handle_t;

typedef struct
{
    int chan_id;
    int voltage_mv;
} esp_ldo_channel_config_t;

esp_err_t esp_ldo_acquire_channel(const esp_ldo_channel_config_t *config,
                                  esp_ldo_channel_handle_t *handle);
esp_err_t esp_ldo_release_channel(esp_ldo_channel_handle_t handle);

#endif /* __BSP_HOST_ESP_LDO_REGULATOR_H__ */
