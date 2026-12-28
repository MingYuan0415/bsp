#ifndef __ESP_CAM_SENSOR_H__
#define __ESP_CAM_SENSOR_H__

#include <stdint.h>
#include "esp_err.h"
#include "esp_sccb_intf.h"

#define ESP_CAM_SENSOR_DVP 1
#define ESP_CAM_SENSOR_PIXFORMAT_YUV422_UYVY 2
#define ESP_CAM_SENSOR_IOC_S_STREAM 3
#define ESP_CAM_SENSOR_IOC_G_REG 4
#define ESP_CAM_SENSOR_IOC_S_REG 5

typedef struct
{
    const char *name;
} esp_cam_sensor_device_t;

typedef struct
{
    esp_sccb_io_handle_t sccb_handle;
    int reset_pin;
    int pwdn_pin;
    int xclk_pin;
    int xclk_freq_hz;
    int sensor_port;
} esp_cam_sensor_config_t;

typedef struct
{
    int format;
    int port;
    int xclk;
    int width;
    int height;
    int fps;
} esp_cam_sensor_format_t;

typedef struct
{
    uint32_t regaddr;
    uint32_t value;
} esp_cam_sensor_reg_val_t;

typedef struct
{
    uint32_t count;
    const esp_cam_sensor_format_t *format_array;
} esp_cam_sensor_format_array_t;

esp_err_t esp_cam_sensor_query_format(esp_cam_sensor_device_t *device,
                                      esp_cam_sensor_format_array_t *formats);
esp_err_t esp_cam_sensor_set_format(esp_cam_sensor_device_t *device,
                                    const esp_cam_sensor_format_t *format);
esp_err_t esp_cam_sensor_ioctl(esp_cam_sensor_device_t *device, uint32_t cmd, void *arg);
esp_err_t esp_cam_sensor_del_dev(esp_cam_sensor_device_t *device);

#endif /* __ESP_CAM_SENSOR_H__ */
