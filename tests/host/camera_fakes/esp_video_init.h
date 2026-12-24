#ifndef __BSP_HOST_ESP_VIDEO_INIT_H__
#define __BSP_HOST_ESP_VIDEO_INIT_H__

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_err.h"

#define ESP_VIDEO_INIT_FLAGS_MIPI_CSI (1U << 0)
#define ESP_VIDEO_INIT_FLAGS_ISP      (1U << 3)

typedef struct
{
    bool init_sccb;
    i2c_master_bus_handle_t i2c_handle;
    uint32_t freq;
} esp_video_init_sccb_config_t;

typedef struct
{
    esp_video_init_sccb_config_t sccb_config;
    gpio_num_t reset_pin;
    gpio_num_t pwdn_pin;
    bool dont_init_ldo;
} esp_video_init_csi_config_t;

typedef struct
{
    const esp_video_init_csi_config_t *csi;
} esp_video_init_config_t;

esp_err_t esp_video_init_with_flags(const esp_video_init_config_t *config,
                                    uint32_t flags);
esp_err_t esp_video_deinit_with_flags(uint32_t flags);

#endif /* __BSP_HOST_ESP_VIDEO_INIT_H__ */
