#include "board_camera_fakes.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <string.h>
#include <sys/mman.h>

#include "board_camera.h"
#include "esp_ldo_regulator.h"
#include "esp_video_device.h"
#include "esp_video_init.h"
#include "esp_video_ioctl.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "linux/videodev2.h"

#define CAM_FAKE_FD (42)

struct cam_fake_mutex
{
    bool used;
    bool locked;
};

cam_fake_state_t cam_fake;

static struct cam_fake_mutex s_mutexes[4];
static unsigned s_live_mutexes;
static int s_ldo_token;
static bool s_mapped[3];
static size_t s_map_lengths[3];
static unsigned char s_storage[3][64];

static void _cam_fake_apply_defaults(void)
{
    cam_fake.cap_flags = V4L2_CAP_VIDEO_CAPTURE;
    cam_fake.sensor_fmt.format = ESP_CAM_SENSOR_PIXFORMAT_RAW10;
    cam_fake.sensor_fmt.width = (uint16_t)BOARD_CAMERA_WIDTH;
    cam_fake.sensor_fmt.height = (uint16_t)BOARD_CAMERA_HEIGHT;
    cam_fake.sensor_fmt.fps = (uint8_t)BOARD_CAMERA_FPS;
    cam_fake.sensor_fmt.mipi_info.lane_num = 2U;
    cam_fake.gfmt_pixelformat = V4L2_PIX_FMT_RGB565;
    cam_fake.gfmt_width = BOARD_CAMERA_WIDTH;
    cam_fake.gfmt_height = BOARD_CAMERA_HEIGHT;
    cam_fake.gfmt_stride = BOARD_CAMERA_WIDTH * 2U;
    cam_fake.reqbufs_errno = EIO;
    cam_fake.fail_querybuf_index = -1;
    cam_fake.fail_mmap_index = -1;
}

void cam_fake_clear_failures(void)
{
    cam_fake.ldo_acquire_err = ESP_OK;
    cam_fake.video_init_err = ESP_OK;
    cam_fake.dq_timeout_errno = 0;
    cam_fake.fail_open = 0;
    cam_fake.fail_close = 0;
    cam_fake.fail_video_deinit = 0;
    cam_fake.fail_ldo_release = 0;
    cam_fake.fail_querycap = 0;
    cam_fake.fail_sensor_fmt = 0;
    cam_fake.fail_reqbufs = 0;
    cam_fake.fail_reqbufs_zero = 0;
    cam_fake.fail_qbuf = 0;
    cam_fake.fail_streamon = 0;
    cam_fake.fail_streamoff = 0;
    cam_fake.reqbufs_count_override = 0U;
    cam_fake.fail_querybuf_index = -1;
    cam_fake.fail_mmap_index = -1;
    cam_fake.dq_index = 0U;
    cam_fake.dq_bytesused = 0U;
    cam_fake.dq_flags = 0U;
    cam_fake.cancel_on_dqbuf = false;
}

void cam_fake_reset(void)
{
    assert(!cam_fake.ldo_held && !cam_fake.video_initialized &&
           !cam_fake.fd_open && !cam_fake.reqbufs_active &&
           !cam_fake.streaming && cam_fake.mapped_count == 0U &&
           s_live_mutexes == 0U);
    memset(&cam_fake, 0, sizeof(cam_fake));
    memset(s_mapped, 0, sizeof(s_mapped));
    memset(s_map_lengths, 0, sizeof(s_map_lengths));
    memset(s_mutexes, 0, sizeof(s_mutexes));
    cam_fake.ticks = 100U;
    _cam_fake_apply_defaults();
}

TickType_t xTaskGetTickCount(void)
{
    return cam_fake.ticks;
}

void vTaskDelay(TickType_t ticks)
{
    assert(ticks > 0U);
    cam_fake.ticks += ticks;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    for (size_t i = 0; i < sizeof(s_mutexes) / sizeof(s_mutexes[0]); ++i)
    {
        if (!s_mutexes[i].used)
        {
            s_mutexes[i].used = true;
            s_mutexes[i].locked = false;
            ++s_live_mutexes;
            ++cam_fake.mutex_created;
            return &s_mutexes[i];
        }
    }
    return NULL;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks)
{
    assert(semaphore != NULL && !semaphore->locked && ticks == portMAX_DELAY);
    semaphore->locked = true;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    assert(semaphore != NULL && semaphore->locked);
    semaphore->locked = false;
    return pdTRUE;
}

void vSemaphoreDelete(SemaphoreHandle_t semaphore)
{
    assert(semaphore != NULL && semaphore->used && !semaphore->locked);
    semaphore->used = false;
    --s_live_mutexes;
    ++cam_fake.mutex_deleted;
}

esp_err_t esp_ldo_acquire_channel(const esp_ldo_channel_config_t *config,
                                  esp_ldo_channel_handle_t *handle)
{
    assert(config != NULL && handle != NULL && !cam_fake.ldo_held);
    assert(config->chan_id == BOARD_CAMERA_CSI_LDO_CHAN &&
           config->voltage_mv == BOARD_CAMERA_CSI_LDO_MV);
    ++cam_fake.ldo_acquire_calls;
    if (cam_fake.ldo_acquire_err != ESP_OK)
    {
        return cam_fake.ldo_acquire_err;
    }
    cam_fake.ldo_held = true;
    *handle = &s_ldo_token;
    return ESP_OK;
}

esp_err_t esp_ldo_release_channel(esp_ldo_channel_handle_t handle)
{
    assert(handle == &s_ldo_token && cam_fake.ldo_held);
    assert(!cam_fake.video_initialized && !cam_fake.fd_open);
    ++cam_fake.ldo_release_calls;
    if (cam_fake.fail_ldo_release > 0)
    {
        --cam_fake.fail_ldo_release;
        return ESP_FAIL;
    }
    cam_fake.ldo_held = false;
    return ESP_OK;
}

esp_err_t esp_video_init_with_flags(const esp_video_init_config_t *config,
                                    uint32_t flags)
{
    const uint32_t expected_flags =
        ESP_VIDEO_INIT_FLAGS_MIPI_CSI | ESP_VIDEO_INIT_FLAGS_ISP;
    assert(config != NULL && config->csi != NULL && !cam_fake.video_initialized);
    assert(flags == expected_flags);
    const esp_video_init_csi_config_t *csi = config->csi;
    assert(!csi->sccb_config.init_sccb &&
           csi->sccb_config.i2c_handle != NULL &&
           csi->sccb_config.freq == BOARD_CAMERA_SCCB_FREQ_HZ);
    assert(csi->reset_pin == GPIO_NUM_NC && csi->pwdn_pin == GPIO_NUM_NC &&
           csi->dont_init_ldo);
    assert(cam_fake.ldo_held);
    ++cam_fake.video_init_calls;
    cam_fake.last_i2c_bus = csi->sccb_config.i2c_handle;
    if (cam_fake.video_init_err != ESP_OK)
    {
        return cam_fake.video_init_err;
    }
    cam_fake.video_initialized = true;
    return ESP_OK;
}

esp_err_t esp_video_deinit_with_flags(uint32_t flags)
{
    assert(flags ==
           (ESP_VIDEO_INIT_FLAGS_MIPI_CSI | ESP_VIDEO_INIT_FLAGS_ISP));
    assert(cam_fake.video_initialized && !cam_fake.fd_open);
    ++cam_fake.video_deinit_calls;
    if (cam_fake.fail_video_deinit > 0)
    {
        --cam_fake.fail_video_deinit;
        return ESP_FAIL;
    }
    cam_fake.video_initialized = false;
    return ESP_OK;
}

int cam_test_open(const char *path, int flags, ...)
{
    assert(strcmp(path, ESP_VIDEO_MIPI_CSI_DEVICE_NAME) == 0);
    assert(flags == O_RDWR && !cam_fake.fd_open);
    ++cam_fake.open_calls;
    if (cam_fake.fail_open > 0)
    {
        --cam_fake.fail_open;
        errno = ENOENT;
        return -1;
    }
    cam_fake.fd_open = true;
    return CAM_FAKE_FD;
}

int cam_test_close(int fd)
{
    assert(fd == CAM_FAKE_FD && cam_fake.fd_open && !cam_fake.streaming);
    ++cam_fake.close_calls;
    if (cam_fake.fail_close > 0)
    {
        --cam_fake.fail_close;
        errno = EIO;
        return -1;
    }
    cam_fake.fd_open = false;
    return 0;
}

void *cam_test_mmap(void *addr, size_t length, int prot, int flags, int fd,
                    off_t offset)
{
    assert(addr == NULL && prot == (PROT_READ | PROT_WRITE) &&
           flags == MAP_SHARED && fd == CAM_FAKE_FD);
    if (offset < 0 || offset >= 3 ||
            (int)offset == cam_fake.fail_mmap_index)
    {
        cam_fake.fail_mmap_index = -1;
        errno = ENOMEM;
        return MAP_FAILED;
    }
    ++cam_fake.mmap_calls;
    const unsigned index = (unsigned)offset;
    assert(!s_mapped[index]);
    s_mapped[index] = true;
    s_map_lengths[index] = length;
    ++cam_fake.mapped_count;
    return s_storage[index];
}

int cam_test_munmap(void *addr, size_t length)
{
    ++cam_fake.munmap_calls;
    for (unsigned i = 0; i < 3U; ++i)
    {
        if (addr == s_storage[i])
        {
            assert(s_mapped[i] && s_map_lengths[i] == length);
            s_mapped[i] = false;
            --cam_fake.mapped_count;
            return 0;
        }
    }
    assert(false);
    return -1;
}

static int _cam_fake_ioctl_reqbufs(struct v4l2_requestbuffers *req)
{
    assert(req->type == V4L2_BUF_TYPE_VIDEO_CAPTURE &&
           req->memory == V4L2_MEMORY_MMAP);
    if (req->count == 0U)
    {
        ++cam_fake.reqbufs_free_calls;
        assert(cam_fake.reqbufs_active && !cam_fake.streaming &&
               cam_fake.mapped_count == 0U);
        if (cam_fake.fail_reqbufs_zero > 0)
        {
            --cam_fake.fail_reqbufs_zero;
            errno = EIO;
            return -1;
        }
        cam_fake.reqbufs_active = false;
        cam_fake.queued_count = 0U;
        return 0;
    }

    ++cam_fake.reqbufs_alloc_calls;
    assert(!cam_fake.reqbufs_active);
    if (cam_fake.fail_reqbufs > 0)
    {
        --cam_fake.fail_reqbufs;
        errno = cam_fake.reqbufs_errno;
        return -1;
    }
    cam_fake.reqbufs_active = true;
    cam_fake.queued_count = 0U;
    if (cam_fake.reqbufs_count_override != 0U)
    {
        req->count = cam_fake.reqbufs_count_override;
        cam_fake.reqbufs_count_override = 0U;
    }
    return 0;
}

static int _cam_fake_ioctl_dqbuf(struct v4l2_buffer *buf)
{
    ++cam_fake.dqbuf_calls;
    assert(cam_fake.streaming && cam_fake.reqbufs_active);
    if (cam_fake.dq_timeout_errno != 0)
    {
        errno = cam_fake.dq_timeout_errno;
        cam_fake.ticks += cam_fake.dq_slice_ms != 0U ?
                          cam_fake.dq_slice_ms : 1U;
        return -1;
    }

    const uint32_t stride = cam_fake.gfmt_stride != 0U ?
                            cam_fake.gfmt_stride : cam_fake.gfmt_width * 2U;
    buf->index = cam_fake.dq_index;
    buf->bytesused = cam_fake.dq_bytesused != 0U ? cam_fake.dq_bytesused :
                     stride * cam_fake.gfmt_height;
    buf->flags = cam_fake.dq_flags;
    cam_fake.dq_index = 0U;
    cam_fake.dq_bytesused = 0U;
    cam_fake.dq_flags = 0U;
    if (cam_fake.queued_count > 0U)
    {
        --cam_fake.queued_count;
    }

    if (cam_fake.cancel_on_dqbuf)
    {
        cam_fake.cancel_on_dqbuf = false;
        cam_fake.cancel_stop_result = board_camera_get_ops()->stop();
    }
    return 0;
}

int cam_test_ioctl(int fd, unsigned long request, ...)
{
    va_list args;
    va_start(args, request);
    void *arg = va_arg(args, void *);
    va_end(args);
    assert(fd == CAM_FAKE_FD && arg != NULL && cam_fake.fd_open);

    switch (request)
    {
    case VIDIOC_QUERYCAP:
        if (cam_fake.fail_querycap > 0)
        {
            --cam_fake.fail_querycap;
            errno = EIO;
            return -1;
        }
        ((struct v4l2_capability *)arg)->capabilities = cam_fake.cap_flags;
        return 0;

    case VIDIOC_G_SENSOR_FMT:
        if (cam_fake.fail_sensor_fmt > 0)
        {
            --cam_fake.fail_sensor_fmt;
            errno = EIO;
            return -1;
        }
        *(esp_cam_sensor_format_t *)arg = cam_fake.sensor_fmt;
        return 0;

    case VIDIOC_S_FMT:
    {
        struct v4l2_format *fmt = arg;
        assert(fmt->type == V4L2_BUF_TYPE_VIDEO_CAPTURE &&
               fmt->fmt.pix.pixelformat == V4L2_PIX_FMT_RGB565 &&
               fmt->fmt.pix.width == BOARD_CAMERA_WIDTH &&
               fmt->fmt.pix.height == BOARD_CAMERA_HEIGHT);
        return 0;
    }

    case VIDIOC_G_FMT:
    {
        struct v4l2_format *fmt = arg;
        assert(fmt->type == V4L2_BUF_TYPE_VIDEO_CAPTURE);
        fmt->fmt.pix.pixelformat = cam_fake.gfmt_pixelformat;
        fmt->fmt.pix.width = cam_fake.gfmt_width;
        fmt->fmt.pix.height = cam_fake.gfmt_height;
        fmt->fmt.pix.bytesperline = cam_fake.gfmt_stride;
        return 0;
    }

    case VIDIOC_REQBUFS:
        return _cam_fake_ioctl_reqbufs(arg);

    case VIDIOC_QUERYBUF:
    {
        struct v4l2_buffer *buf = arg;
        assert(buf->type == V4L2_BUF_TYPE_VIDEO_CAPTURE &&
               buf->memory == V4L2_MEMORY_MMAP && buf->index < 3U);
        if ((int)buf->index == cam_fake.fail_querybuf_index)
        {
            cam_fake.fail_querybuf_index = -1;
            errno = EIO;
            return -1;
        }
        buf->length = BOARD_CAMERA_WIDTH * BOARD_CAMERA_HEIGHT * 2U;
        buf->m.offset = (int32_t)buf->index;
        return 0;
    }

    case VIDIOC_QBUF:
    {
        struct v4l2_buffer *buf = arg;
        assert(buf->index < 3U);
        if (cam_fake.fail_qbuf > 0)
        {
            --cam_fake.fail_qbuf;
            errno = EIO;
            return -1;
        }
        assert(cam_fake.reqbufs_active && cam_fake.queued_count < 3U);
        ++cam_fake.queued_count;
        ++cam_fake.qbuf_calls;
        return 0;
    }

    case VIDIOC_S_DQBUF_TIMEOUT:
    {
        const struct timeval *timeout = arg;
        cam_fake.dq_slice_ms = (TickType_t)(timeout->tv_sec * 1000L +
                                            timeout->tv_usec / 1000L);
        return 0;
    }

    case VIDIOC_DQBUF:
        return _cam_fake_ioctl_dqbuf(arg);

    case VIDIOC_STREAMON:
        ++cam_fake.streamon_calls;
        assert(cam_fake.reqbufs_active && !cam_fake.streaming);
        if (cam_fake.fail_streamon > 0)
        {
            --cam_fake.fail_streamon;
            errno = EIO;
            return -1;
        }
        cam_fake.streaming = true;
        return 0;

    case VIDIOC_STREAMOFF:
        ++cam_fake.streamoff_calls;
        assert(cam_fake.streaming);
        if (cam_fake.fail_streamoff > 0)
        {
            --cam_fake.fail_streamoff;
            errno = EIO;
            return -1;
        }
        cam_fake.streaming = false;
        cam_fake.queued_count = 0U;
        return 0;

    default:
        assert(false);
        return -1;
    }
}
