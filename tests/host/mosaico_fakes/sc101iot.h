#ifndef __SC101IOT_H__
#define __SC101IOT_H__

#include "esp_cam_sensor.h"

#define SC101IOT_SCCB_ADDR 0x68

esp_cam_sensor_device_t *sc101iot_detect(esp_cam_sensor_config_t *config);

#endif /* __SC101IOT_H__ */
