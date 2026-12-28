#ifndef __OV3640_H__
#define __OV3640_H__

#include "esp_cam_sensor.h"

#define OV3640_SCCB_ADDR 0x3c

esp_cam_sensor_device_t *ov3640_detect(esp_cam_sensor_config_t *config);

#endif /* __OV3640_H__ */
