#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include "board_camera_dvp.h"
#include "esp_cache.h"
#include "esp_cam_ctlr_dvp.h"
#include "esp_heap_caps.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hal/cam_ll.h"

#define FRAME_BYTES (BOARD_CAMERA_WIDTH * BOARD_CAMERA_HEIGHT * 2U)
#define DMA_BYTES (BOARD_CAMERA_WIDTH * (BOARD_CAMERA_HEIGHT + 1U) * 2U)

typedef struct fake_queue
{
    unsigned length;
    unsigned size;
    unsigned head;
    unsigned count;
    unsigned char *data;
} fake_queue_t;

static unsigned g_live_queues;
static unsigned g_live_allocs;
static TickType_t g_ticks;
static int g_alloc_calls;
static int g_fail_alloc_call;
static unsigned g_done_calls;
static int g_del_calls;
static bool g_started;
static bool g_enabled;
static bool g_backup;
static esp_cam_ctlr_dvp_config_t g_cfg;
static esp_cam_ctlr_dvp_pin_config_t g_pins;
static esp_cam_ctlr_evt_cbs_t g_cbs;
static void *g_cb_ctx;
static esp_cam_ctlr_trans_t g_current;
static bool g_fail_disable;
static unsigned g_fifo_resets;
static bool g_stop_on_receive;
static bool g_fail_ctlr_start;

static void reset_world(void)
{
    assert(g_live_queues == 0);
    assert(g_live_allocs == 0);
    g_ticks = 0;
    g_alloc_calls = 0;
    g_fail_alloc_call = 0;
    g_done_calls = 0;
    g_del_calls = 0;
    g_started = false;
    g_enabled = false;
    g_backup = false;
    g_fifo_resets = 0;
    g_stop_on_receive = false;
    g_fail_ctlr_start = false;
    memset(&g_cbs, 0, sizeof(g_cbs));
    memset(&g_current, 0, sizeof(g_current));
}

static void assert_clean(void)
{
    assert(g_live_queues == 0);
    assert(g_live_allocs == 0);
    assert(!g_started);
    assert(!g_enabled);
}

QueueHandle_t xQueueCreate(unsigned length, unsigned size)
{
    fake_queue_t *q = calloc(1, sizeof(*q));
    assert(q != NULL);
    q->data = malloc(length * size);
    assert(q->data != NULL);
    q->length = length;
    q->size = size;
    ++g_live_queues;
    return q;
}

void vQueueDelete(QueueHandle_t handle)
{
    if (handle == NULL)
    {
        return;
    }
    fake_queue_t *q = handle;
    --g_live_queues;
    free(q->data);
    free(q);
}

static BaseType_t queue_send(fake_queue_t *q, const void *item)
{
    if (q->count == q->length)
    {
        return pdFALSE;
    }
    unsigned slot = (q->head + q->count) % q->length;
    memcpy(q->data + slot * q->size, item, q->size);
    ++q->count;
    return pdTRUE;
}

BaseType_t xQueueSend(QueueHandle_t handle, const void *item, TickType_t wait)
{
    (void)wait;
    return queue_send(handle, item);
}

BaseType_t xQueueSendFromISR(QueueHandle_t handle, const void *item, BaseType_t *wake)
{
    if (wake != NULL)
    {
        *wake = pdFALSE;
    }
    return queue_send(handle, item);
}

BaseType_t xQueueReceive(QueueHandle_t handle, void *item, TickType_t wait)
{
    fake_queue_t *q = handle;
    if (q->count == 0 && wait > 0 && g_stop_on_receive)
    {
        g_stop_on_receive = false;
        assert(board_camera_dvp_stop() == ESP_ERR_TIMEOUT);
        assert(g_live_allocs == 2 && g_live_queues == 2 && q->count == 1);
    }
    if (q->count == 0)
    {
        if (wait != portMAX_DELAY)
        {
            g_ticks += wait;
        }
        return pdFALSE;
    }
    memcpy(item, q->data + q->head * q->size, q->size);
    q->head = (q->head + 1U) % q->length;
    --q->count;
    return pdTRUE;
}

BaseType_t xQueueReceiveFromISR(QueueHandle_t handle, void *item, BaseType_t *wake)
{
    (void)wake;
    return xQueueReceive(handle, item, 0);
}

void *esp_cam_ctlr_alloc_buffer(esp_cam_ctlr_handle_t handle, size_t size, uint32_t caps)
{
    (void)handle;
    assert(caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA));
    assert(size > FRAME_BYTES);
    ++g_alloc_calls;
    if (g_alloc_calls == g_fail_alloc_call)
    {
        return NULL;
    }
    void *p = malloc(size);
    assert(p != NULL);
    ++g_live_allocs;
    return p;
}

void heap_caps_free(void *ptr)
{
    if (ptr == NULL)
    {
        return;
    }
    assert(g_live_allocs > 0);
    --g_live_allocs;
    free(ptr);
}

esp_err_t esp_cache_msync(void *addr, size_t size, int flags)
{
    assert(addr != NULL && size == 128);
    assert(flags == (ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE));
    return ESP_OK;
}

void cam_ll_fifo_reset(int id)
{
    assert(id == 0);
    ++g_fifo_resets;
}

TickType_t xTaskGetTickCount(void)
{
    return g_ticks;
}

void vTaskDelay(TickType_t ticks)
{
    g_ticks += ticks;
}

esp_err_t esp_cam_new_dvp_ctlr(const esp_cam_ctlr_dvp_config_t *cfg, esp_cam_ctlr_handle_t *out)
{
    g_cfg = *cfg;
    g_pins = *cfg->pin;
    g_cfg.pin = &g_pins;
    *out = &g_cbs;
    return ESP_OK;
}

esp_err_t esp_cam_ctlr_register_event_callbacks(esp_cam_ctlr_handle_t handle,
        const esp_cam_ctlr_evt_cbs_t *cbs, void *ctx)
{
    (void)handle;
    g_cbs = *cbs;
    g_cb_ctx = ctx;
    return ESP_OK;
}

esp_err_t esp_cam_ctlr_enable(esp_cam_ctlr_handle_t handle)
{
    (void)handle;
    g_enabled = true;
    return ESP_OK;
}

esp_err_t esp_cam_ctlr_disable(esp_cam_ctlr_handle_t handle)
{
    (void)handle;
    assert(!g_started && g_enabled);
    if (g_fail_disable)
    {
        return ESP_FAIL;
    }
    g_enabled = false;
    return ESP_OK;
}

esp_err_t esp_cam_ctlr_start(esp_cam_ctlr_handle_t handle)
{
    (void)handle;
    g_started = true;
    esp_cam_ctlr_trans_t next = {0};
    g_cbs.on_get_new_trans(NULL, &next, g_cb_ctx);
    assert(next.buffer != NULL);
    g_current = next;
    g_backup = false;
    return g_fail_ctlr_start ? ESP_FAIL : ESP_OK;
}

esp_err_t esp_cam_ctlr_stop(esp_cam_ctlr_handle_t handle)
{
    (void)handle;
    assert(g_started);
    g_started = false;
    return ESP_OK;
}

esp_err_t esp_cam_ctlr_del(esp_cam_ctlr_handle_t handle)
{
    (void)handle;
    assert(!g_started && !g_enabled);
    ++g_del_calls;
    return ESP_OK;
}

/* IDF asks for the next buffer at EOF before finishing the current one. */
static void pump(size_t received)
{
    esp_cam_ctlr_trans_t next = {0};
    (void)g_cbs.on_get_new_trans(NULL, &next, g_cb_ctx);
    if (!g_backup)
    {
        esp_cam_ctlr_trans_t done = g_current;
        done.received_size = received;
        ++g_done_calls;
        (void)g_cbs.on_trans_finished(NULL, &done, g_cb_ctx);
    }
    if (next.buffer != NULL)
    {
        g_current = next;
        g_backup = false;
    }
    else
    {
        g_current = (esp_cam_ctlr_trans_t)
        {
            0
        };
        g_backup = true;
    }
}

static void overwrite_tail(void)
{
    if (!g_backup)
    {
        memset((unsigned char *)g_current.buffer + FRAME_BYTES - 16U, 0x5a, 16);
    }
}

static void acquire_valid(bsp_camera_frame_t *frame)
{
    for (unsigned i = 0; i < 8; ++i)
    {
        overwrite_tail();
        pump(DMA_BYTES);
        if (board_camera_dvp_acquire(frame, 0) == ESP_OK)
        {
            return;
        }
    }
    assert(!"expected a valid frame");
}

static void test_stream(void)
{
    reset_world();
    assert(board_camera_dvp_start() == ESP_OK);
    assert(g_pins.data_width == CAM_CTLR_DATA_WIDTH_8);
    const int expected_data[8] = {16, 15, 33, 4, 14, 12, 18, 13};
    for (unsigned i = 0; i < 8; ++i)
    {
        assert(g_pins.data_io[i] == expected_data[i]);
    }
    assert(g_pins.vsync_io == 55 && g_pins.de_io == 19 && g_pins.pclk_io == 17);
    assert(g_pins.xclk_io == GPIO_NUM_NC);
    assert(g_cfg.h_res == BOARD_CAMERA_WIDTH && g_cfg.v_res == BOARD_CAMERA_HEIGHT + 1U);
    assert(g_cfg.input_data_color_type == CAM_CTLR_COLOR_YUV422_UYVY);
    assert(g_cfg.output_data_color_type == CAM_CTLR_COLOR_YUV422_UYVY);
    assert(g_cfg.cam_data_width == 8 && g_cfg.external_xtal && !g_cfg.bk_buffer_dis);
    assert(g_current.buflen == DMA_BYTES && g_fifo_resets == 1);
    assert(board_camera_dvp_acquire(NULL, 0) == ESP_ERR_INVALID_ARG);

    bsp_camera_frame_t frame;
    for (unsigned i = 0; i < 2; ++i)
    {
        pump(DMA_BYTES);
        assert(board_camera_dvp_acquire(&frame, 0) == ESP_ERR_TIMEOUT);
    }
    assert(frame.data == NULL);

    pump(DMA_BYTES); /* recycled buffer still carries the right-margin sentinel */
    assert(board_camera_dvp_acquire(&frame, 20) == ESP_ERR_TIMEOUT);
    assert(frame.data == NULL);
    overwrite_tail();
    pump(FRAME_BYTES - 1U); /* short payload is rejected even without sentinel */
    assert(board_camera_dvp_acquire(&frame, 0) == ESP_ERR_TIMEOUT);

    acquire_valid(&frame);
    assert(frame.size == FRAME_BYTES && frame.width == BOARD_CAMERA_WIDTH);
    assert(frame.height == BOARD_CAMERA_HEIGHT && frame.stride == BOARD_CAMERA_WIDTH * 2U);
    assert(frame.pixel_format == BSP_CAMERA_PIXEL_FORMAT_UYVY && frame.sequence != 0);
    bsp_camera_frame_t stale = frame;
    bsp_camera_frame_t again;
    assert(board_camera_dvp_acquire(&again, 0) == ESP_ERR_INVALID_STATE);
    bsp_camera_frame_t bad = frame;
    bad.data = (unsigned char *)frame.data + 1;
    assert(board_camera_dvp_release(&bad) == ESP_ERR_INVALID_ARG);
    bad = frame;
    bad.sequence++;
    assert(board_camera_dvp_release(&bad) == ESP_ERR_INVALID_ARG);
    assert(frame.data != NULL);

    unsigned done_before = g_done_calls;
    pump(DMA_BYTES); /* free queue empty while frame borrowed: mount backup */
    assert(g_done_calls == done_before + 1 && g_backup);
    pump(DMA_BYTES); /* IDF backup completion is never reported to user */
    assert(g_done_calls == done_before + 1);
    assert(board_camera_dvp_release(&frame) == ESP_OK);
    assert(board_camera_dvp_release(&frame) == ESP_ERR_INVALID_STATE);
    assert(board_camera_dvp_release(&stale) == ESP_ERR_INVALID_STATE);

    bsp_camera_frame_t next;
    acquire_valid(&next);
    assert(board_camera_dvp_release(&stale) == ESP_ERR_INVALID_ARG);
    assert(board_camera_dvp_release(&next) == ESP_OK);
    g_fail_disable = true;
    assert(board_camera_dvp_stop() == ESP_FAIL && g_live_allocs == 2);
    g_fail_disable = false;
    assert(board_camera_dvp_stop() == ESP_OK);
    assert(board_camera_dvp_stop() == ESP_OK);
    assert_clean();
}

static void test_stop_timeout_and_partial_start(void)
{
    reset_world();
    assert(board_camera_dvp_start() == ESP_OK);
    bsp_camera_frame_t frame;
    for (unsigned i = 0; i < 2; ++i)
    {
        pump(DMA_BYTES);
        assert(board_camera_dvp_acquire(&frame, 0) == ESP_ERR_TIMEOUT);
    }
    acquire_valid(&frame);
    TickType_t before = xTaskGetTickCount();
    assert(board_camera_dvp_stop() == ESP_ERR_TIMEOUT);
    assert(xTaskGetTickCount() - before >= pdMS_TO_TICKS(250));
    assert(board_camera_dvp_acquire(&frame, 0) == ESP_ERR_INVALID_STATE);
    assert(board_camera_dvp_release(&frame) == ESP_OK);
    assert(board_camera_dvp_stop() == ESP_OK);
    assert_clean();

    reset_world();
    g_fail_alloc_call = 2;
    assert(board_camera_dvp_start() == ESP_ERR_NO_MEM);
    assert(g_alloc_calls == 2);
    assert(board_camera_dvp_stop() == ESP_OK);
    assert(g_del_calls == 1);
    assert_clean();
    assert(board_camera_dvp_start() == ESP_OK);
    assert(board_camera_dvp_stop() == ESP_OK);
    assert_clean();
}

static void test_interleaved_stop_and_start_failure(void)
{
    reset_world();
    assert(board_camera_dvp_start() == ESP_OK);
    bsp_camera_frame_t frame;
    g_stop_on_receive = true;
    assert(board_camera_dvp_acquire(&frame, 50) == ESP_ERR_INVALID_STATE);
    assert(frame.data == NULL && !g_stop_on_receive);
    assert(board_camera_dvp_stop() == ESP_OK);
    assert_clean();

    reset_world();
    g_fail_ctlr_start = true;
    assert(board_camera_dvp_start() == ESP_FAIL);
    g_fail_ctlr_start = false;
    assert(g_started && g_enabled && g_live_allocs == 2);
    assert(board_camera_dvp_stop() == ESP_OK);
    assert(g_del_calls == 1);
    assert_clean();
    assert(board_camera_dvp_start() == ESP_OK);
    assert(board_camera_dvp_stop() == ESP_OK);
    assert_clean();
}

int main(void)
{
    test_stream();
    test_stop_timeout_and_partial_start();
    test_interleaved_stop_and_start_failure();
    return 0;
}
