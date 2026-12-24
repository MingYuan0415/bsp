#ifndef __BSP_HOST_ESP_CAM_SENSOR_TYPES_H__
#define __BSP_HOST_ESP_CAM_SENSOR_TYPES_H__

#include <stdint.h>

typedef enum
{
    ESP_CAM_SENSOR_PIXFORMAT_RGB565 = 0,
    ESP_CAM_SENSOR_PIXFORMAT_RAW8,
    ESP_CAM_SENSOR_PIXFORMAT_RAW10,
} esp_cam_sensor_output_format_t;

typedef struct
{
    esp_cam_sensor_output_format_t format;
    uint16_t width;
    uint16_t height;
    uint8_t fps;
    struct
    {
        uint32_t lane_num;
    } mipi_info;
} esp_cam_sensor_format_t;

#endif /* __BSP_HOST_ESP_CAM_SENSOR_TYPES_H__ */
