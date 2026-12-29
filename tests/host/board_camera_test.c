#include <assert.h>
#include <errno.h>

#include "board_camera.h"
#include "board_camera_fakes.h"
#include "bsp_hal.h"
#include "esp_video_ioctl.h"
#include "freertos/task.h"
#include "linux/videodev2.h"

static int s_i2c_token;

static void _cam_reset_idle(void)
{
    cam_fake_clear_failures();
    assert(board_camera_deinit() == ESP_OK);
    cam_fake_reset();
}

static void _cam_assert_released(void)
{
    assert(!board_camera_has_resources() && !board_camera_is_available());
    assert(!cam_fake.ldo_held && !cam_fake.video_initialized &&
           !cam_fake.fd_open && !cam_fake.reqbufs_active &&
           !cam_fake.streaming && cam_fake.mapped_count == 0U);
    assert(cam_fake.mutex_created == cam_fake.mutex_deleted);
}

static void _cam_assert_pool_released(void)
{
    assert(!cam_fake.reqbufs_active && !cam_fake.streaming &&
           cam_fake.mapped_count == 0U);
    assert(board_camera_is_available());
}

static void _cam_init_ok(void)
{
    assert(board_camera_init(&s_i2c_token) == ESP_OK);
    assert(board_camera_is_available() && cam_fake.last_i2c_bus == &s_i2c_token);
    assert(!cam_fake.streaming);
}

static void test_camera_probe_failures(void)
{
    _cam_reset_idle();
    assert(board_camera_init(NULL) == ESP_ERR_INVALID_ARG);
    assert(cam_fake.ldo_acquire_calls == 0U);

    cam_fake.ldo_acquire_err = ESP_ERR_NO_MEM;
    assert(board_camera_init(&s_i2c_token) == ESP_ERR_NO_MEM);
    _cam_assert_released();
    assert(cam_fake.ldo_release_calls == 0U);
    _cam_reset_idle();

    cam_fake.video_init_err = ESP_FAIL;
    assert(board_camera_init(&s_i2c_token) == ESP_FAIL);
    _cam_assert_released();
    assert(cam_fake.ldo_acquire_calls == 1U &&
           cam_fake.ldo_release_calls == 1U &&
           cam_fake.video_deinit_calls == 0U);
    _cam_reset_idle();

    cam_fake.fail_open = 1;
    assert(board_camera_init(&s_i2c_token) == ESP_FAIL);
    _cam_assert_released();
    assert(cam_fake.open_calls == 1U && cam_fake.close_calls == 0U &&
           cam_fake.video_deinit_calls == 1U);
    _cam_reset_idle();

    cam_fake.fail_querycap = 1;
    assert(board_camera_init(&s_i2c_token) == ESP_ERR_NOT_SUPPORTED);
    _cam_assert_released();
    _cam_reset_idle();

    cam_fake.cap_flags = 0U;
    assert(board_camera_init(&s_i2c_token) == ESP_ERR_NOT_SUPPORTED);
    _cam_assert_released();
    _cam_reset_idle();

    cam_fake.fail_sensor_fmt = 1;
    assert(board_camera_init(&s_i2c_token) == ESP_FAIL);
    _cam_assert_released();

    for (int field = 0; field < 5; ++field)
    {
        _cam_reset_idle();
        switch (field)
        {
        case 0:
            cam_fake.sensor_fmt.format = ESP_CAM_SENSOR_PIXFORMAT_RAW8;
            break;
        case 1:
            cam_fake.sensor_fmt.width = (uint16_t)(BOARD_CAMERA_WIDTH - 2U);
            break;
        case 2:
            cam_fake.sensor_fmt.height = (uint16_t)(BOARD_CAMERA_HEIGHT - 2U);
            break;
        case 3:
            cam_fake.sensor_fmt.fps = (uint8_t)(BOARD_CAMERA_FPS - 1U);
            break;
        default:
            cam_fake.sensor_fmt.mipi_info.lane_num = 1U;
            break;
        }
        assert(board_camera_init(&s_i2c_token) == ESP_ERR_INVALID_RESPONSE);
        _cam_assert_released();
    }

    _cam_reset_idle();
    _cam_init_ok();
    assert(board_camera_init(&s_i2c_token) == ESP_OK);
    assert(cam_fake.ldo_acquire_calls == 2U && cam_fake.ldo_release_calls == 1U);
    assert(board_camera_deinit() == ESP_OK);
    _cam_assert_released();
}

static void test_camera_start_failures(void)
{
    const bsp_camera_ops_t *ops = board_camera_get_ops();
    bsp_camera_frame_t frame;

    _cam_reset_idle();
    assert(ops->start() == ESP_ERR_INVALID_STATE);
    assert(ops->stop() == ESP_OK);
    assert(ops->acquire_frame(&frame, 10U) == ESP_ERR_INVALID_STATE);

    _cam_init_ok();
    cam_fake.fail_reqbufs = 1;
    cam_fake.reqbufs_errno = ENOMEM;
    assert(ops->start() == ESP_ERR_NO_MEM);
    _cam_assert_pool_released();
    assert(ops->start() == ESP_OK && ops->stop() == ESP_OK);

    cam_fake.fail_reqbufs = 1;
    cam_fake.reqbufs_errno = EIO;
    assert(ops->start() == ESP_FAIL);
    _cam_assert_pool_released();
    assert(ops->start() == ESP_OK && ops->stop() == ESP_OK);

    unsigned free_before = cam_fake.reqbufs_free_calls;
    cam_fake.reqbufs_count_override = 2U;
    assert(ops->start() == ESP_FAIL);
    assert(cam_fake.reqbufs_free_calls == free_before + 1U);
    _cam_assert_pool_released();
    assert(ops->start() == ESP_OK && ops->stop() == ESP_OK);

    cam_fake.fail_querybuf_index = 1;
    assert(ops->start() == ESP_FAIL);
    _cam_assert_pool_released();
    assert(ops->start() == ESP_OK && ops->stop() == ESP_OK);

    cam_fake.fail_mmap_index = 1;
    assert(ops->start() == ESP_ERR_NO_MEM);
    _cam_assert_pool_released();
    assert(ops->start() == ESP_OK && ops->stop() == ESP_OK);

    unsigned mmap_before = cam_fake.mmap_calls;
    cam_fake.fail_qbuf = 1;
    assert(ops->start() == ESP_FAIL);
    assert(cam_fake.mmap_calls == mmap_before + 1U);
    assert(cam_fake.mmap_calls == cam_fake.munmap_calls);
    _cam_assert_pool_released();
    assert(ops->start() == ESP_OK && ops->stop() == ESP_OK);

    cam_fake.fail_streamon = 1;
    assert(ops->start() == ESP_FAIL);
    _cam_assert_pool_released();
    assert(ops->start() == ESP_OK && ops->stop() == ESP_OK);

    for (int field = 0; field < 4; ++field)
    {
        switch (field)
        {
        case 0:
            cam_fake.gfmt_pixelformat = V4L2_PIX_FMT_YUYV;
            break;
        case 1:
            cam_fake.gfmt_width = 640U;
            break;
        case 2:
            cam_fake.gfmt_height = 720U;
            break;
        default:
            cam_fake.gfmt_stride = BOARD_CAMERA_WIDTH * 2U - 2U;
            break;
        }
        assert(ops->start() == ESP_ERR_INVALID_RESPONSE);
        _cam_assert_pool_released();
        cam_fake.gfmt_pixelformat = V4L2_PIX_FMT_RGB565;
        cam_fake.gfmt_width = BOARD_CAMERA_WIDTH;
        cam_fake.gfmt_height = BOARD_CAMERA_HEIGHT;
        cam_fake.gfmt_stride = BOARD_CAMERA_WIDTH * 2U;
    }

    cam_fake.gfmt_stride = 0U;
    assert(ops->start() == ESP_OK);
    assert(ops->acquire_frame(&frame, 0U) == ESP_OK);
    assert(frame.stride == BOARD_CAMERA_WIDTH * 2U);
    assert(ops->release_frame(&frame) == ESP_OK);
    assert(ops->stop() == ESP_OK);
    assert(board_camera_deinit() == ESP_OK);
    _cam_assert_released();
}

static void test_camera_borrow_contract(void)
{
    const bsp_camera_ops_t *ops = board_camera_get_ops();
    bsp_camera_frame_t frame, stale = {0};
    uint32_t last_sequence = 0U;

    _cam_reset_idle();
    _cam_init_ok();
    for (int cycle = 0; cycle < 3; ++cycle)
    {
        assert(ops->start() == ESP_OK);
        unsigned streamon_before = cam_fake.streamon_calls;
        assert(ops->start() == ESP_OK &&
               cam_fake.streamon_calls == streamon_before);
        assert(ops->acquire_frame(NULL, 0U) == ESP_ERR_INVALID_ARG);
        assert(ops->acquire_frame(&frame, 100U) == ESP_OK);
        assert(frame.data != NULL && frame.width == BOARD_CAMERA_WIDTH &&
               frame.height == BOARD_CAMERA_HEIGHT &&
               frame.stride == BOARD_CAMERA_WIDTH * 2U &&
               frame.size == (size_t)frame.stride * frame.height &&
               frame.pixel_format == BSP_CAMERA_PIXEL_FORMAT_RGB565 &&
               frame.sequence > last_sequence);
        last_sequence = frame.sequence;
        assert(ops->acquire_frame(&stale, 0U) == ESP_ERR_INVALID_STATE);
        assert(ops->release_frame(NULL) == ESP_ERR_INVALID_ARG);

        bsp_camera_frame_t wrong = frame;
        ++wrong.sequence;
        assert(ops->release_frame(&wrong) == ESP_ERR_INVALID_STATE);
        wrong = frame;
        wrong.data = &wrong;
        assert(ops->release_frame(&wrong) == ESP_ERR_INVALID_STATE);
        assert(ops->release_frame(&frame) == ESP_OK);
        assert(frame.data == NULL && frame.size == 0U &&
               frame.sequence == 0U);
        assert(ops->release_frame(&frame) == ESP_ERR_INVALID_STATE);
        assert(ops->stop() == ESP_OK && ops->stop() == ESP_OK);
        assert(ops->acquire_frame(&frame, 0U) == ESP_ERR_INVALID_STATE);

        assert(ops->start() == ESP_OK);
        assert(ops->acquire_frame(&frame, 100U) == ESP_OK);
        if (cycle > 0)
        {
            assert(ops->release_frame(&stale) == ESP_ERR_INVALID_STATE);
        }
        stale = frame;
        assert(ops->release_frame(&frame) == ESP_OK);
        assert(ops->stop() == ESP_OK);
    }
    assert(board_camera_deinit() == ESP_OK);
    _cam_assert_released();
    assert(cam_fake.mmap_calls == cam_fake.munmap_calls);
}

static void test_camera_bad_frame_and_timeout(void)
{
    const bsp_camera_ops_t *ops = board_camera_get_ops();
    bsp_camera_frame_t frame;
    const uint32_t min_bytes = BOARD_CAMERA_WIDTH * BOARD_CAMERA_HEIGHT * 2U;

    _cam_reset_idle();
    _cam_init_ok();
    assert(ops->start() == ESP_OK);

    unsigned qbuf_before = cam_fake.qbuf_calls;
    cam_fake.dq_flags = V4L2_BUF_FLAG_ERROR;
    assert(ops->acquire_frame(&frame, 10U) == ESP_ERR_INVALID_RESPONSE);
    assert(frame.data == NULL && cam_fake.qbuf_calls == qbuf_before + 1U);

    const uint32_t bad_sizes[] =
    {
        min_bytes - 1U, min_bytes + 1U
    };
    for (size_t i = 0; i < sizeof(bad_sizes) / sizeof(bad_sizes[0]); ++i)
    {
        qbuf_before = cam_fake.qbuf_calls;
        cam_fake.dq_bytesused = bad_sizes[i];
        assert(ops->acquire_frame(&frame, 10U) == ESP_ERR_INVALID_RESPONSE);
        assert(frame.data == NULL &&
               cam_fake.qbuf_calls == qbuf_before + 1U);
    }

    qbuf_before = cam_fake.qbuf_calls;
    cam_fake.dq_index = 3U;
    assert(ops->acquire_frame(&frame, 10U) == ESP_ERR_INVALID_RESPONSE);
    assert(cam_fake.qbuf_calls == qbuf_before);
    assert(ops->acquire_frame(&frame, 10U) == ESP_OK);
    assert(ops->release_frame(&frame) == ESP_OK);

    unsigned dqbuf_before = cam_fake.dqbuf_calls;
    cam_fake.dq_timeout_errno = ETIMEDOUT;
    assert(ops->acquire_frame(&frame, 0U) == ESP_ERR_TIMEOUT);
    assert(cam_fake.dqbuf_calls == dqbuf_before + 1U);

    cam_fake.dq_timeout_errno = EAGAIN;
    dqbuf_before = cam_fake.dqbuf_calls;
    assert(ops->acquire_frame(&frame, 0U) == ESP_ERR_TIMEOUT);
    assert(cam_fake.dqbuf_calls == dqbuf_before + 1U);

    cam_fake.dq_timeout_errno = ETIMEDOUT;
    TickType_t start_tick = xTaskGetTickCount();
    dqbuf_before = cam_fake.dqbuf_calls;
    assert(ops->acquire_frame(&frame, 120U) == ESP_ERR_TIMEOUT);
    assert(xTaskGetTickCount() - start_tick >= 120U);
    unsigned attempts = cam_fake.dqbuf_calls - dqbuf_before;
    assert(attempts >= 3U && attempts <= 5U);
    cam_fake.dq_timeout_errno = 0;

    assert(ops->acquire_frame(&frame, 10U) == ESP_OK);
    assert(ops->release_frame(&frame) == ESP_OK);
    assert(ops->stop() == ESP_OK);
    assert(board_camera_deinit() == ESP_OK);
    _cam_assert_released();
}

static void test_camera_stop_timeout_and_cancel(void)
{
    const bsp_camera_ops_t *ops = board_camera_get_ops();
    bsp_camera_frame_t frame, other;

    _cam_reset_idle();
    _cam_init_ok();
    assert(ops->start() == ESP_OK);
    assert(ops->acquire_frame(&frame, 10U) == ESP_OK);

    unsigned streamoff_before = cam_fake.streamoff_calls;
    unsigned reqbufs_free_before = cam_fake.reqbufs_free_calls;
    assert(ops->stop() == ESP_ERR_TIMEOUT);
    assert(cam_fake.streamoff_calls == streamoff_before &&
           cam_fake.reqbufs_free_calls == reqbufs_free_before);
    assert(cam_fake.streaming && cam_fake.reqbufs_active &&
           board_camera_is_available());
    assert(ops->start() == ESP_ERR_INVALID_STATE);
    assert(ops->acquire_frame(&other, 0U) == ESP_ERR_INVALID_STATE);

    assert(ops->release_frame(&frame) == ESP_OK);
    assert(ops->stop() == ESP_OK);
    assert(cam_fake.streamoff_calls == streamoff_before + 1U &&
           !cam_fake.reqbufs_active);

    assert(ops->start() == ESP_OK);
    assert(ops->acquire_frame(&frame, 10U) == ESP_OK);
    assert(ops->release_frame(&frame) == ESP_OK);
    assert(ops->stop() == ESP_OK);

    assert(ops->start() == ESP_OK);
    cam_fake.cancel_on_dqbuf = true;
    assert(ops->acquire_frame(&frame, 500U) == ESP_ERR_INVALID_STATE);
    assert(cam_fake.cancel_stop_result == ESP_ERR_TIMEOUT &&
           frame.data == NULL && !cam_fake.cancel_on_dqbuf);
    assert(ops->stop() == ESP_OK);

    assert(ops->start() == ESP_OK);
    assert(ops->acquire_frame(&frame, 10U) == ESP_OK);
    assert(ops->release_frame(&frame) == ESP_OK);
    assert(ops->stop() == ESP_OK);
    assert(board_camera_deinit() == ESP_OK);
    _cam_assert_released();
    assert(cam_fake.mmap_calls == cam_fake.munmap_calls);
}

static void test_camera_release_retries(void)
{
    const bsp_camera_ops_t *ops = board_camera_get_ops();

    _cam_reset_idle();
    _cam_init_ok();
    assert(ops->start() == ESP_OK);
    cam_fake.fail_streamoff = 1;
    unsigned streamoff_before = cam_fake.streamoff_calls;
    assert(ops->stop() == ESP_FAIL);
    assert(cam_fake.streaming && cam_fake.reqbufs_active);
    assert(ops->stop() == ESP_OK);
    assert(cam_fake.streamoff_calls == streamoff_before + 2U &&
           !cam_fake.streaming && !cam_fake.reqbufs_active);

    assert(ops->start() == ESP_OK);
    cam_fake.fail_reqbufs_zero = 1;
    assert(ops->stop() == ESP_FAIL);
    assert(!cam_fake.streaming && cam_fake.reqbufs_active &&
           cam_fake.mapped_count == 0U);
    streamoff_before = cam_fake.streamoff_calls;
    assert(ops->stop() == ESP_OK);
    assert(cam_fake.streamoff_calls == streamoff_before &&
           !cam_fake.reqbufs_active);

    cam_fake.fail_streamon = 1;
    cam_fake.fail_reqbufs_zero = 1;
    assert(ops->start() == ESP_FAIL);
    assert(cam_fake.reqbufs_active && cam_fake.mapped_count == 0U);
    assert(ops->start() == ESP_OK);
    assert(ops->stop() == ESP_OK);
    assert(cam_fake.mmap_calls == cam_fake.munmap_calls);

    assert(ops->start() == ESP_OK);
    cam_fake.fail_close = 1;
    assert(board_camera_deinit() == ESP_FAIL);
    assert(board_camera_has_resources() && cam_fake.fd_open &&
           cam_fake.video_initialized && cam_fake.ldo_held);
    assert(cam_fake.mutex_created > cam_fake.mutex_deleted);
    assert(board_camera_deinit() == ESP_OK);
    _cam_assert_released();

    _cam_init_ok();
    cam_fake.fail_video_deinit = 1;
    assert(board_camera_deinit() == ESP_FAIL);
    assert(!cam_fake.fd_open && cam_fake.video_initialized &&
           cam_fake.ldo_held && board_camera_has_resources());
    assert(board_camera_deinit() == ESP_OK);
    _cam_assert_released();

    _cam_init_ok();
    cam_fake.fail_ldo_release = 1;
    assert(board_camera_deinit() == ESP_FAIL);
    assert(!cam_fake.fd_open && !cam_fake.video_initialized &&
           cam_fake.ldo_held && board_camera_has_resources());
    assert(board_camera_deinit() == ESP_OK);
    _cam_assert_released();
}

static void test_camera_hal_registration(void)
{
    _cam_reset_idle();
    assert(bsp_init() == ESP_OK);
    assert((bsp_get_capabilities() & BSP_CAPABILITY_CAMERA) != 0U);
    assert(bsp_hal_get_camera_left_connector() == NULL);
    const bsp_camera_ops_t *registered = bsp_hal_get_camera();
    const bsp_camera_ops_t *expected = board_camera_get_ops();
    assert(registered != NULL && registered->max_fps == 45U &&
           registered->start == expected->start &&
           registered->stop == expected->stop &&
           registered->acquire_frame == expected->acquire_frame &&
           registered->release_frame == expected->release_frame);
    assert(registered->is_available() && !cam_fake.streaming);
    assert(bsp_deinit() == ESP_OK);
    assert(bsp_hal_get_camera() == NULL && !board_camera_has_resources());
    _cam_assert_released();

    for (int cause = 0; cause < 3; ++cause)
    {
        _cam_reset_idle();
        if (cause == 0)
        {
            cam_fake.video_init_err = ESP_FAIL;
        }
        else if (cause == 1)
        {
            cam_fake.ldo_acquire_err = ESP_FAIL;
        }
        else
        {
            cam_fake.fail_open = 1;
        }
        assert(bsp_init() == ESP_OK);
        assert((bsp_get_capabilities() & BSP_CAPABILITY_CAMERA) == 0U);
        assert(bsp_hal_get_camera() == NULL);
        assert(bsp_deinit() == ESP_OK);
        _cam_assert_released();
    }
    _cam_reset_idle();
}

void board_camera_test_run(void)
{
    test_camera_probe_failures();
    test_camera_start_failures();
    test_camera_borrow_contract();
    test_camera_bad_frame_and_timeout();
    test_camera_stop_timeout_and_cancel();
    test_camera_release_retries();
    test_camera_hal_registration();
}
