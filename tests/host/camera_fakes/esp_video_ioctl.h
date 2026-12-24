#ifndef __BSP_HOST_ESP_VIDEO_IOCTL_H__
#define __BSP_HOST_ESP_VIDEO_IOCTL_H__

#include <sys/ioctl.h>
#include <sys/time.h>

#include "linux/videodev2.h"
#include "esp_cam_sensor_types.h"

#ifndef BASE_VIDIOC_PRIVATE
    #define BASE_VIDIOC_PRIVATE 192
#endif

#define VIDIOC_G_SENSOR_FMT \
    _IOWR('V', BASE_VIDIOC_PRIVATE + 2, esp_cam_sensor_format_t)
#ifndef VIDIOC_S_DQBUF_TIMEOUT
#define VIDIOC_S_DQBUF_TIMEOUT \
    _IOWR('V', BASE_VIDIOC_PRIVATE + 6, struct timeval)
#endif

#endif /* __BSP_HOST_ESP_VIDEO_IOCTL_H__ */
