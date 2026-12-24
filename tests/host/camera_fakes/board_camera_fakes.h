#ifndef __BSP_HOST_BOARD_CAMERA_FAKES_H__
#define __BSP_HOST_BOARD_CAMERA_FAKES_H__

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_cam_sensor_types.h"
#include "freertos/FreeRTOS.h"

/** @brief State, fault-injection knobs and counters for the camera host fakes. */
typedef struct cam_fake_state
{
    /* Persistent probe errors (non-zero / ESP_OK disables). */
    esp_err_t ldo_acquire_err;
    esp_err_t video_init_err;
    int dq_timeout_errno;

    /* Countdown failures: each call consumes 1 until 0, then succeeds. */
    int fail_open;
    int fail_close;
    int fail_video_deinit;
    int fail_ldo_release;
    int fail_querycap;
    int fail_sensor_fmt;
    int fail_reqbufs;
    int fail_reqbufs_zero;
    int fail_qbuf;
    int fail_streamon;
    int fail_streamoff;

    int reqbufs_errno;
    uint32_t reqbufs_count_override;
    int fail_querybuf_index;
    int fail_mmap_index;

    /* G_FMT response overrides and one-shot sensor format. */
    uint32_t cap_flags;
    esp_cam_sensor_format_t sensor_fmt;
    uint32_t gfmt_pixelformat;
    uint32_t gfmt_width;
    uint32_t gfmt_height;
    uint32_t gfmt_stride;

    /* One-shot DQBUF delivery and cancellation hooks. */
    uint32_t dq_index;
    uint32_t dq_bytesused;
    uint32_t dq_flags;
    bool cancel_on_dqbuf;

    /* Observable fake resource state. */
    bool ldo_held;
    bool video_initialized;
    bool fd_open;
    bool reqbufs_active;
    bool streaming;
    uint32_t mapped_count;
    uint32_t queued_count;
    TickType_t dq_slice_ms;
    TickType_t ticks;
    esp_err_t cancel_stop_result;
    i2c_master_bus_handle_t last_i2c_bus;

    /* Call counters. */
    unsigned ldo_acquire_calls;
    unsigned ldo_release_calls;
    unsigned video_init_calls;
    unsigned video_deinit_calls;
    unsigned open_calls;
    unsigned close_calls;
    unsigned mmap_calls;
    unsigned munmap_calls;
    unsigned mutex_created;
    unsigned mutex_deleted;
    unsigned reqbufs_alloc_calls;
    unsigned reqbufs_free_calls;
    unsigned qbuf_calls;
    unsigned dqbuf_calls;
    unsigned streamon_calls;
    unsigned streamoff_calls;
} cam_fake_state_t;

extern cam_fake_state_t cam_fake;

/** @brief Reset counters and knobs; asserts no fake resource is still held. */
void cam_fake_reset(void);

/** @brief Clear only fault-injection knobs so cleanup can be retried. */
void cam_fake_clear_failures(void);

/** @brief Syscall replacements compiled into board_camera.c only. */
int cam_test_open(const char *path, int flags, ...);
int cam_test_close(int fd);
int cam_test_ioctl(int fd, unsigned long request, ...);
void *cam_test_mmap(void *addr, size_t length, int prot, int flags, int fd,
                    off_t offset);
int cam_test_munmap(void *addr, size_t length);

/** @brief Run all P4 camera backend and HAL integration checks. */
void board_camera_test_run(void);

#endif /* __BSP_HOST_BOARD_CAMERA_FAKES_H__ */
