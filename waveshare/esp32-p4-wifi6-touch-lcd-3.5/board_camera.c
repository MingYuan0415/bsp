#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "esp_ldo_regulator.h"
#include "esp_video_device.h"
#include "esp_video_init.h"
#include "esp_video_ioctl.h"
#include "linux/videodev2.h"

#include "board_camera.h"
#include "bsp_hal.h"
#ifdef MT_CAMERA_PROBE
    #include "camera_probe.h"
    #include "esp_video_isp_ioctl.h"
#endif

#define DBG_TAG "board_camera"
#include "mt_log.h"

#define BOARD_CAMERA_VIDEO_FLAGS \
    (ESP_VIDEO_INIT_FLAGS_MIPI_CSI | ESP_VIDEO_INIT_FLAGS_ISP)
#define BOARD_CAMERA_BUFFER_COUNT       (3U)
/* Bound each DQBUF wait so a stop/deinit never waits indefinitely on a frame. */
#define BOARD_CAMERA_DQBUF_SLICE_MS     (50U)
#define BOARD_CAMERA_DRAIN_TIMEOUT_MS   (200U)

typedef struct board_camera_state
{
    int fd;
    bool ldo_acquired;
    bool video_initialized;
    bool streaming;
    bool reqbufs_active;
    bool stop_requested;
    bool in_acquire;
    bool frame_held;
    uint32_t held_index;
    uint32_t sequence;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    esp_ldo_channel_handle_t ldo_handle;
    void *buffers[BOARD_CAMERA_BUFFER_COUNT];
    size_t buffer_lengths[BOARD_CAMERA_BUFFER_COUNT];
    SemaphoreHandle_t lock;
} board_camera_state_t;

static board_camera_state_t s_cam =
{
    .fd = -1,
    .width = BOARD_CAMERA_WIDTH,
    .height = BOARD_CAMERA_HEIGHT,
    .stride = BOARD_CAMERA_WIDTH * 2U,
};

static void _board_camera_lock(void)
{
    if (s_cam.lock != NULL)
    {
        xSemaphoreTake(s_cam.lock, portMAX_DELAY);
    }
}

static void _board_camera_unlock(void)
{
    if (s_cam.lock != NULL)
    {
        xSemaphoreGive(s_cam.lock);
    }
}

bool board_camera_is_available(void)
{
    return s_cam.ldo_acquired && s_cam.video_initialized && s_cam.fd >= 0;
}

bool board_camera_has_resources(void)
{
    return s_cam.ldo_acquired || s_cam.video_initialized || s_cam.fd >= 0 ||
           s_cam.reqbufs_active;
}

static bool _board_camera_is_idle_locked(void)
{
    return !s_cam.in_acquire && !s_cam.frame_held;
}

/* munmap() in esp_video 2.6.0 always succeeds; REQBUFS(0) releases the pool. */
static esp_err_t _board_camera_release_buffers(int fd)
{
    for (uint32_t i = 0; i < BOARD_CAMERA_BUFFER_COUNT; ++i)
    {
        if (s_cam.buffers[i] != NULL)
        {
            (void)munmap(s_cam.buffers[i], s_cam.buffer_lengths[i]);
            s_cam.buffers[i] = NULL;
            s_cam.buffer_lengths[i] = 0U;
        }
    }

    _board_camera_lock();
    s_cam.frame_held = false;
    _board_camera_unlock();

    if (s_cam.reqbufs_active)
    {
        struct v4l2_requestbuffers req;
        memset(&req, 0, sizeof(req));
        req.count = 0U;
        req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        req.memory = V4L2_MEMORY_MMAP;
        if (fd < 0 || ioctl(fd, VIDIOC_REQBUFS, &req) != 0)
        {
            LOG_E("VIDIOC_REQBUFS(0) failed: errno=%d", errno);
            return ESP_FAIL;
        }
        s_cam.reqbufs_active = false;
    }
    return ESP_OK;
}

static bool _board_camera_queue_buffer(int fd, uint32_t index)
{
    struct v4l2_buffer buf;
    memset(&buf, 0, sizeof(buf));
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    buf.index = index;
    if (ioctl(fd, VIDIOC_QBUF, &buf) != 0)
    {
        LOG_E("VIDIOC_QBUF[%u] failed: errno=%d", index, errno);
        return false;
    }
    return true;
}

static esp_err_t _camera_start(void)
{
    if (!board_camera_is_available())
    {
        return ESP_ERR_INVALID_STATE;
    }

    _board_camera_lock();
    if (s_cam.stop_requested)
    {
        _board_camera_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    if (s_cam.streaming)
    {
        _board_camera_unlock();
        return ESP_OK;
    }
    const bool need_cleanup = s_cam.reqbufs_active;
    _board_camera_unlock();

    const int fd = s_cam.fd;
    if (need_cleanup &&
            _board_camera_release_buffers(fd) != ESP_OK)
    {
        return ESP_FAIL;
    }

    esp_err_t err = ESP_OK;
    int buf_type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

    struct v4l2_format fmt;
    memset(&fmt, 0, sizeof(fmt));
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = BOARD_CAMERA_WIDTH;
    fmt.fmt.pix.height = BOARD_CAMERA_HEIGHT;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_RGB565;
    fmt.fmt.pix.field = V4L2_FIELD_NONE;
    if (ioctl(fd, VIDIOC_S_FMT, &fmt) != 0)
    {
        LOG_E("VIDIOC_S_FMT failed: errno=%d", errno);
        return ESP_FAIL;
    }

    memset(&fmt, 0, sizeof(fmt));
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(fd, VIDIOC_G_FMT, &fmt) != 0)
    {
        LOG_E("VIDIOC_G_FMT failed: errno=%d", errno);
        return ESP_FAIL;
    }
    if (fmt.fmt.pix.pixelformat != V4L2_PIX_FMT_RGB565 ||
            fmt.fmt.pix.width != BOARD_CAMERA_WIDTH ||
            fmt.fmt.pix.height != BOARD_CAMERA_HEIGHT ||
            (fmt.fmt.pix.bytesperline != 0U &&
             fmt.fmt.pix.bytesperline < fmt.fmt.pix.width * 2U))
    {
        LOG_E("unexpected G_FMT: pixelformat=0x%x %ux%u stride=%u",
              fmt.fmt.pix.pixelformat, fmt.fmt.pix.width, fmt.fmt.pix.height,
              fmt.fmt.pix.bytesperline);
        return ESP_ERR_INVALID_RESPONSE;
    }

    struct v4l2_requestbuffers req;
    memset(&req, 0, sizeof(req));
    req.count = BOARD_CAMERA_BUFFER_COUNT;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (ioctl(fd, VIDIOC_REQBUFS, &req) != 0)
    {
        const int saved_errno = errno;
        LOG_E("VIDIOC_REQBUFS failed: errno=%d", saved_errno);
        return saved_errno == ENOMEM ? ESP_ERR_NO_MEM : ESP_FAIL;
    }
    s_cam.reqbufs_active = true;
    if (req.count != BOARD_CAMERA_BUFFER_COUNT)
    {
        LOG_E("VIDIOC_REQBUFS count mismatch: %u", req.count);
        err = ESP_FAIL;
        goto exit;
    }

    for (uint32_t i = 0; i < req.count; ++i)
    {
        struct v4l2_buffer buf;
        memset(&buf, 0, sizeof(buf));
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        if (ioctl(fd, VIDIOC_QUERYBUF, &buf) != 0)
        {
            LOG_E("VIDIOC_QUERYBUF[%u] failed: errno=%d", i, errno);
            err = ESP_FAIL;
            goto exit;
        }
        void *addr = mmap(NULL, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED,
                          fd, buf.m.offset);
        if (addr == MAP_FAILED)
        {
            LOG_E("mmap[%u] failed: errno=%d", i, errno);
            err = ESP_ERR_NO_MEM;
            goto exit;
        }
        s_cam.buffers[i] = addr;
        s_cam.buffer_lengths[i] = buf.length;

        if (!_board_camera_queue_buffer(fd, i))
        {
            err = ESP_FAIL;
            goto exit;
        }
    }

    if (ioctl(fd, VIDIOC_STREAMON, &buf_type) != 0)
    {
        LOG_E("VIDIOC_STREAMON failed: errno=%d", errno);
        err = ESP_FAIL;
        goto exit;
    }

    _board_camera_lock();
    s_cam.width = fmt.fmt.pix.width;
    s_cam.height = fmt.fmt.pix.height;
    s_cam.stride = fmt.fmt.pix.bytesperline != 0U ?
                   fmt.fmt.pix.bytesperline : fmt.fmt.pix.width * 2U;
    s_cam.frame_held = false;
    s_cam.in_acquire = false;
    s_cam.stop_requested = false;
    s_cam.streaming = true;
    _board_camera_unlock();
    return ESP_OK;

exit:
    (void)_board_camera_release_buffers(fd);
    return err;
}

static esp_err_t _camera_stop(void)
{
    _board_camera_lock();
    const bool active = s_cam.streaming || s_cam.stop_requested ||
                        s_cam.reqbufs_active;
    if (!active)
    {
        _board_camera_unlock();
        return ESP_OK;
    }
    s_cam.stop_requested = true;
    const bool was_streaming = s_cam.streaming;
    const int fd = s_cam.fd;
    _board_camera_unlock();

    const TickType_t start_tick = xTaskGetTickCount();
    const TickType_t max_ticks = pdMS_TO_TICKS(BOARD_CAMERA_DRAIN_TIMEOUT_MS);
    while (true)
    {
        _board_camera_lock();
        const bool idle = _board_camera_is_idle_locked();
        _board_camera_unlock();
        if (idle)
        {
            break;
        }
        if ((TickType_t)(xTaskGetTickCount() - start_tick) >= max_ticks)
        {
            LOG_E("camera frame readers did not drain");
            return ESP_ERR_TIMEOUT;
        }
        vTaskDelay(1);
    }

    if (fd >= 0 && was_streaming)
    {
        int buf_type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        if (ioctl(fd, VIDIOC_STREAMOFF, &buf_type) != 0)
        {
            LOG_W("VIDIOC_STREAMOFF failed: errno=%d", errno);
            return ESP_FAIL;
        }
    }

    _board_camera_lock();
    s_cam.streaming = false;
    _board_camera_unlock();

    const esp_err_t release_err = _board_camera_release_buffers(fd);
    if (release_err != ESP_OK)
    {
        return release_err;
    }

    _board_camera_lock();
    s_cam.stop_requested = false;
    _board_camera_unlock();
    return ESP_OK;
}

static esp_err_t _camera_acquire_frame(bsp_camera_frame_t *frame,
                                       uint32_t timeout_ms)
{
    if (frame == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    _board_camera_lock();
    if (!s_cam.streaming || s_cam.stop_requested || s_cam.frame_held ||
            s_cam.in_acquire)
    {
        _board_camera_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    memset(frame, 0, sizeof(*frame));
    s_cam.in_acquire = true;
    const int fd = s_cam.fd;
    _board_camera_unlock();

    esp_err_t result = ESP_ERR_TIMEOUT;
#ifdef MT_CAMERA_PROBE
    int target = camera_probe_take_target();
    if (target > 0)
    {
        struct v4l2_ext_control control = {.id = V4L2_CID_EXPOSURE, .value = target};
        struct v4l2_ext_controls controls =
        {
            .ctrl_class = V4L2_CID_CAMERA_CLASS, .count = 1, .controls = &control,
        };
        camera_probe_target_result(ioctl(fd, VIDIOC_S_EXT_CTRLS, &controls) == 0);
    }
#endif
    const TickType_t start_tick = xTaskGetTickCount();
    TickType_t max_ticks = pdMS_TO_TICKS(timeout_ms);
    if (timeout_ms > 0U && max_ticks == 0U)
    {
        max_ticks = 1U;
    }

    while (true)
    {
        _board_camera_lock();
        const bool cancelled = !s_cam.streaming || s_cam.stop_requested;
        _board_camera_unlock();
        if (cancelled)
        {
            result = ESP_ERR_INVALID_STATE;
            break;
        }

        uint32_t slice_ms = 0U;
        if (timeout_ms > 0U)
        {
            const TickType_t elapsed = xTaskGetTickCount() - start_tick;
            if (elapsed >= max_ticks)
            {
                result = ESP_ERR_TIMEOUT;
                break;
            }
            slice_ms = pdTICKS_TO_MS(max_ticks - elapsed);
            if (slice_ms == 0U)
            {
                slice_ms = 1U;
            }
            if (slice_ms > BOARD_CAMERA_DQBUF_SLICE_MS)
            {
                slice_ms = BOARD_CAMERA_DQBUF_SLICE_MS;
            }
        }

        struct timeval dq_timeout =
        {
            .tv_sec = (time_t)(slice_ms / 1000U),
            .tv_usec = (suseconds_t)((slice_ms % 1000U) * 1000U),
        };
        if (ioctl(fd, VIDIOC_S_DQBUF_TIMEOUT, &dq_timeout) != 0)
        {
            LOG_E("set DQBUF timeout failed: errno=%d", errno);
            result = ESP_FAIL;
            break;
        }

        struct v4l2_buffer buf;
        memset(&buf, 0, sizeof(buf));
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        if (ioctl(fd, VIDIOC_DQBUF, &buf) != 0)
        {
            const int saved_errno = errno;
            if (saved_errno != ETIMEDOUT && saved_errno != EAGAIN)
            {
                LOG_E("VIDIOC_DQBUF failed: errno=%d", saved_errno);
                result = ESP_FAIL;
                break;
            }
            if (timeout_ms == 0U ||
                    (TickType_t)(xTaskGetTickCount() - start_tick) >= max_ticks)
            {
                result = ESP_ERR_TIMEOUT;
                break;
            }
            continue;
        }

        _board_camera_lock();
        const uint32_t width = s_cam.width;
        const uint32_t height = s_cam.height;
        const uint32_t stride = s_cam.stride;
        const uint64_t min_bytes = (uint64_t)stride * height;
        const bool valid_frame = buf.index < BOARD_CAMERA_BUFFER_COUNT &&
                                 s_cam.buffers[buf.index] != NULL &&
                                 (buf.flags & V4L2_BUF_FLAG_ERROR) == 0U &&
                                 buf.bytesused >= min_bytes &&
                                 buf.bytesused <= s_cam.buffer_lengths[buf.index];
        const bool cancelled_now = !s_cam.streaming || s_cam.stop_requested;
        if (!cancelled_now && valid_frame)
        {
            const uint32_t sequence = ++s_cam.sequence;
            s_cam.held_index = buf.index;
            s_cam.frame_held = true;
            frame->data = s_cam.buffers[buf.index];
            frame->size = buf.bytesused;
            frame->width = width;
            frame->height = height;
            frame->stride = stride;
            frame->pixel_format = BSP_CAMERA_PIXEL_FORMAT_RGB565;
            frame->sequence = sequence;
            _board_camera_unlock();
            result = ESP_OK;
            break;
        }
        _board_camera_unlock();

        /* Requeue a valid dequeued index so STREAMOFF never deadlocks. */
        if (buf.index < BOARD_CAMERA_BUFFER_COUNT &&
                !_board_camera_queue_buffer(fd, buf.index))
        {
            _board_camera_lock();
            s_cam.stop_requested = true;
            _board_camera_unlock();
            result = ESP_FAIL;
            break;
        }
        result = cancelled_now ? ESP_ERR_INVALID_STATE : ESP_ERR_INVALID_RESPONSE;
        break;
    }

    _board_camera_lock();
    s_cam.in_acquire = false;
    _board_camera_unlock();
    return result;
}

static esp_err_t _camera_release_frame(bsp_camera_frame_t *frame)
{
    if (frame == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }

    _board_camera_lock();
    if (!s_cam.frame_held || frame->sequence != s_cam.sequence ||
            frame->data != s_cam.buffers[s_cam.held_index])
    {
        _board_camera_unlock();
        return ESP_ERR_INVALID_STATE;
    }
    const int fd = s_cam.fd;
    const uint32_t index = s_cam.held_index;
    _board_camera_unlock();

    if (fd < 0 || !_board_camera_queue_buffer(fd, index))
    {
        _board_camera_lock();
        s_cam.frame_held = false;
        s_cam.stop_requested = true;
        _board_camera_unlock();
        return ESP_FAIL;
    }

    _board_camera_lock();
    s_cam.frame_held = false;
    _board_camera_unlock();
    memset(frame, 0, sizeof(*frame));
    return ESP_OK;
}

static const bsp_camera_ops_t s_camera_ops =
{
    .is_available = board_camera_is_available,
    .start = _camera_start,
    .stop = _camera_stop,
    .acquire_frame = _camera_acquire_frame,
    .release_frame = _camera_release_frame,
    .max_fps = BOARD_CAMERA_FPS,
};

const bsp_camera_ops_t *board_camera_get_ops(void)
{
    return &s_camera_ops;
}

esp_err_t board_camera_init(i2c_master_bus_handle_t i2c_bus)
{
    if (i2c_bus == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (board_camera_has_resources() || s_cam.lock != NULL)
    {
        const esp_err_t clean_err = board_camera_deinit();
        if (clean_err != ESP_OK)
        {
            return clean_err;
        }
    }
    if (s_cam.lock == NULL)
    {
        s_cam.lock = xSemaphoreCreateMutex();
        if (s_cam.lock == NULL)
        {
            return ESP_ERR_NO_MEM;
        }
    }

    esp_err_t err = ESP_OK;
    const esp_ldo_channel_config_t ldo_config =
    {
        .chan_id = BOARD_CAMERA_CSI_LDO_CHAN,
        .voltage_mv = BOARD_CAMERA_CSI_LDO_MV,
    };
    const esp_video_init_csi_config_t csi_config =
    {
        .sccb_config =
        {
            .init_sccb = false,
            .i2c_handle = i2c_bus,
            .freq = BOARD_CAMERA_SCCB_FREQ_HZ,
        },
        .reset_pin = BOARD_CAMERA_RESET_PIN,
        .pwdn_pin = BOARD_CAMERA_PWDN_PIN,
        .dont_init_ldo = true,
    };
    const esp_video_init_config_t video_config =
    {
        .csi = &csi_config,
    };

    err = esp_ldo_acquire_channel(&ldo_config, &s_cam.ldo_handle);
    if (err != ESP_OK)
    {
        LOG_W("CSI LDO3 2500mV acquire failed: %s", esp_err_to_name(err));
        goto exit;
    }
    s_cam.ldo_acquired = true;

    err = esp_video_init_with_flags(&video_config, BOARD_CAMERA_VIDEO_FLAGS);
    if (err != ESP_OK)
    {
        LOG_W("esp_video MIPI-CSI init failed (camera absent?): %s",
              esp_err_to_name(err));
        goto exit;
    }
    s_cam.video_initialized = true;

    s_cam.fd = open(ESP_VIDEO_MIPI_CSI_DEVICE_NAME, O_RDWR);
    if (s_cam.fd < 0)
    {
        LOG_W("open %s failed: errno=%d", ESP_VIDEO_MIPI_CSI_DEVICE_NAME,
              errno);
        err = ESP_FAIL;
        goto exit;
    }

    struct v4l2_capability cap;
    memset(&cap, 0, sizeof(cap));
    if (ioctl(s_cam.fd, VIDIOC_QUERYCAP, &cap) != 0 ||
            (cap.capabilities & V4L2_CAP_VIDEO_CAPTURE) == 0U)
    {
        LOG_W("camera node lacks VIDEO_CAPTURE: errno=%d", errno);
        err = ESP_ERR_NOT_SUPPORTED;
        goto exit;
    }

    /* esp_video auto-detects the sensor; verify the active OV5647 mode. */
    esp_cam_sensor_format_t sensor_fmt;
    memset(&sensor_fmt, 0, sizeof(sensor_fmt));
    if (ioctl(s_cam.fd, VIDIOC_G_SENSOR_FMT, &sensor_fmt) != 0)
    {
        LOG_W("VIDIOC_G_SENSOR_FMT failed: errno=%d", errno);
        err = ESP_FAIL;
        goto exit;
    }
    if (sensor_fmt.format != ESP_CAM_SENSOR_PIXFORMAT_RAW10 ||
            sensor_fmt.width != BOARD_CAMERA_WIDTH ||
            sensor_fmt.height != BOARD_CAMERA_HEIGHT ||
            sensor_fmt.fps != BOARD_CAMERA_FPS ||
            sensor_fmt.mipi_info.lane_num != 2U)
    {
        LOG_W("unexpected sensor fmt: format=%d %ux%u@%u lanes=%u",
              (int)sensor_fmt.format, (unsigned)sensor_fmt.width,
              (unsigned)sensor_fmt.height, (unsigned)sensor_fmt.fps,
              (unsigned)sensor_fmt.mipi_info.lane_num);
        err = ESP_ERR_INVALID_RESPONSE;
        goto exit;
    }

    s_cam.width = BOARD_CAMERA_WIDTH;
    s_cam.height = BOARD_CAMERA_HEIGHT;
    s_cam.stride = BOARD_CAMERA_WIDTH * 2U;
    s_cam.streaming = false;
    s_cam.reqbufs_active = false;
    s_cam.stop_requested = false;
    s_cam.in_acquire = false;
    s_cam.frame_held = false;
    LOG_I("camera probe OK: RAW10 %ux%u@%u lanes=%u -> ISP RGB565",
          (unsigned)sensor_fmt.width, (unsigned)sensor_fmt.height,
          (unsigned)sensor_fmt.fps, (unsigned)sensor_fmt.mipi_info.lane_num);
    return ESP_OK;

exit:
    if (board_camera_deinit() != ESP_OK)
    {
        LOG_W("camera init rollback incomplete");
    }
    return err;
}

esp_err_t board_camera_deinit(void)
{
    esp_err_t err = _camera_stop();
    if (err != ESP_OK)
    {
        return err;
    }

    if (s_cam.fd >= 0)
    {
        if (close(s_cam.fd) != 0)
        {
            LOG_W("close camera fd failed: errno=%d", errno);
            return ESP_FAIL;
        }
        s_cam.fd = -1;
    }

    /* esp_video refuses to tear down cleanly while a capture fd stays open. */
    if (s_cam.video_initialized)
    {
        err = esp_video_deinit_with_flags(BOARD_CAMERA_VIDEO_FLAGS);
        if (err != ESP_OK)
        {
            LOG_W("esp_video deinit failed: %s", esp_err_to_name(err));
            return err;
        }
        s_cam.video_initialized = false;
    }

    if (s_cam.ldo_acquired)
    {
        err = esp_ldo_release_channel(s_cam.ldo_handle);
        if (err != ESP_OK)
        {
            LOG_W("LDO release failed: %s", esp_err_to_name(err));
            return err;
        }
        s_cam.ldo_acquired = false;
        s_cam.ldo_handle = NULL;
    }

    if (!board_camera_has_resources() && s_cam.lock != NULL)
    {
        vSemaphoreDelete(s_cam.lock);
        s_cam.lock = NULL;
    }
    return ESP_OK;
}

#ifdef MT_CAMERA_PROBE
bool camera_probe_isp(int red, int blue, int contrast, int saturation)
{
    _board_camera_lock();
    bool ok = false;
    int fd = -1;
    if (!s_cam.streaming || s_cam.stop_requested)
    {
        goto exit;
    }
    fd = open(ESP_VIDEO_ISP1_DEVICE_NAME, O_RDWR);
    if (fd < 0)
    {
        goto exit;
    }
    esp_video_isp_wb_t wb =
    {
        .enable = true, .red_gain = red / 1000.0f, .blue_gain = blue / 1000.0f,
    };
    struct v4l2_ext_control ctrl[] =
    {
        {.id = V4L2_CID_USER_ESP_ISP_WB, .p_u8 = (uint8_t *)&wb, .size = sizeof(wb)},
        {.id = V4L2_CID_CONTRAST, .value = contrast},
        {.id = V4L2_CID_SATURATION, .value = saturation},
    };
    struct v4l2_ext_controls controls =
    {
        .ctrl_class = V4L2_CTRL_CLASS_USER, .count = 3, .controls = ctrl,
    };
    ok = (red == 0 || ioctl(fd, VIDIOC_S_EXT_CTRLS, &controls) == 0) &&
         ioctl(fd, VIDIOC_G_EXT_CTRLS, &controls) == 0;
    if (ok)
    {
        LOG_I("isp wb=%d r=%d b=%d c=%d s=%d", wb.enable,
              (int)(wb.red_gain * 1000), (int)(wb.blue_gain * 1000),
              (int)ctrl[1].value, (int)ctrl[2].value);
    }

exit:
    if (fd >= 0)
    {
        close(fd);
    }
    _board_camera_unlock();
    return ok;
}
#endif
