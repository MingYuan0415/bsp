#include "board_camera_dvp.h"

#include <string.h>
#include "esp_cache.h"
#include "esp_cam_ctlr_dvp.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hal/cam_ll.h"

#define CAMERA_STRIDE (BOARD_CAMERA_WIDTH * 2U)
#define CAMERA_BYTES (CAMERA_STRIDE * BOARD_CAMERA_HEIGHT)
#define CAMERA_BUFFERS 2U
#define CAMERA_STOP_MS 250U
/* IDF 6.1 uses h_res * v_res as GDMA capacity. EOF comes from VSYNC.
 * Leave space after the active pixels for the tail of the last burst. */
#define CAMERA_DMA_ROWS (BOARD_CAMERA_HEIGHT + 1U)
#define CAMERA_DMA_BYTES (CAMERA_STRIDE * CAMERA_DMA_ROWS)

typedef struct camera_dma_frame
{
    void *buffer;
    size_t size;
} camera_dma_frame_t;

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static struct
{
    esp_cam_ctlr_handle_t controller;
    QueueHandle_t free;
    QueueHandle_t ready;
    void *buffers[CAMERA_BUFFERS];
    bool enabled;
    bool started;
    bool streaming;
    bool acquiring;
    void *borrowed;
    uint32_t sequence;
    unsigned warmup;
} s_dvp;

static const esp_cam_ctlr_dvp_pin_config_t s_pins =
{
    .data_width = CAM_CTLR_DATA_WIDTH_8,
    .data_io = {16, 15, 33, 4, 14, 12, 18, 13},
    .vsync_io = 55,
    .de_io = 19,
    .pclk_io = 17,
    .xclk_io = GPIO_NUM_NC,
};

/* Non-JPEG DVP reports the allocation size even on a short first frame.
 * Put a sentinel in the right margin, outside the 480-pixel preview crop.
 * Flush it before handing the buffer to IDF, which invalidates on completion. */
static const uint8_t s_tail[] =
{
    0xa5, 0x00, 0x57, 0xff, 0x15, 0xe3, 0x42, 0x63,
    0xdd, 0x00, 0xef, 0x83, 0x71, 0x22, 0xff, 0xfe
};

static uint8_t *_camera_tail(void *buffer)
{
    return (uint8_t *)buffer + CAMERA_BYTES - sizeof(s_tail);
}

static esp_err_t _camera_recycle(void *buffer)
{
    memcpy(_camera_tail(buffer), s_tail, sizeof(s_tail));
    esp_err_t result = esp_cache_msync((uint8_t *)buffer + CAMERA_BYTES - 128U, 128U,
                                       ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
    if (result != ESP_OK)
    {
        return result;
    }
    return xQueueSend(s_dvp.free, &buffer, 0) == pdTRUE ? ESP_OK : ESP_ERR_INVALID_STATE;
}

/* The DVP driver asks for the next buffer before returning the previous one.
 * An empty queue selects its internal backup, never a borrowed or ready frame. */
static bool IRAM_ATTR _camera_get_buffer(esp_cam_ctlr_handle_t controller,
        esp_cam_ctlr_trans_t *transaction, void *context)
{
    (void)controller;
    (void)context;
    cam_ll_fifo_reset(CAM_LL_GET_HW(0));
    void *buffer = NULL;
    (void)xQueueReceiveFromISR(s_dvp.free, &buffer, NULL);
    transaction->buffer = buffer;
    transaction->buflen = buffer != NULL ? CAMERA_DMA_BYTES : 0;
    return false;
}

static bool IRAM_ATTR _camera_frame_done(esp_cam_ctlr_handle_t controller,
        esp_cam_ctlr_trans_t *transaction, void *context)
{
    (void)controller;
    (void)context;
    BaseType_t wake = pdFALSE;
    camera_dma_frame_t frame = {transaction->buffer, transaction->received_size};
    (void)xQueueSendFromISR(s_dvp.ready, &frame, &wake);
    return wake == pdTRUE;
}

esp_err_t board_camera_dvp_start(void)
{
    if (s_dvp.controller != NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }
    const esp_cam_ctlr_dvp_config_t config =
    {
        .ctlr_id = 0,
        .clk_src = CAM_CLK_SRC_DEFAULT,
        .h_res = BOARD_CAMERA_WIDTH,
        .v_res = CAMERA_DMA_ROWS,
        .input_data_color_type = CAM_CTLR_COLOR_YUV422_UYVY,
        .output_data_color_type = CAM_CTLR_COLOR_YUV422_UYVY,
        .cam_data_width = 8,
        .external_xtal = 1,
        .dma_burst_size = 64,
        .pin = &s_pins,
    };
    const esp_cam_ctlr_evt_cbs_t callbacks =
    {
        .on_get_new_trans = _camera_get_buffer,
        .on_trans_finished = _camera_frame_done,
    };
    esp_err_t result = esp_cam_new_dvp_ctlr(&config, &s_dvp.controller);
    if (result != ESP_OK)
    {
        return result;
    }
    s_dvp.free = xQueueCreate(CAMERA_BUFFERS, sizeof(void *));
    s_dvp.ready = xQueueCreate(CAMERA_BUFFERS + 1U, sizeof(camera_dma_frame_t));
    if (s_dvp.free == NULL || s_dvp.ready == NULL)
    {
        return ESP_ERR_NO_MEM;
    }
    for (size_t i = 0; i < CAMERA_BUFFERS; ++i)
    {
        s_dvp.buffers[i] = esp_cam_ctlr_alloc_buffer(s_dvp.controller, CAMERA_DMA_BYTES,
            MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA);
        if (s_dvp.buffers[i] == NULL)
        {
            return ESP_ERR_NO_MEM;
        }
        result = _camera_recycle(s_dvp.buffers[i]);
        if (result != ESP_OK)
        {
            return result;
        }
    }
    result = esp_cam_ctlr_register_event_callbacks(s_dvp.controller, &callbacks, NULL);
    if (result == ESP_OK)
    {
        result = esp_cam_ctlr_enable(s_dvp.controller);
    }
    if (result == ESP_OK)
    {
        s_dvp.enabled = true;
        /* IDF transitions to STARTED before attempting the initial DMA mount. */
        s_dvp.started = true;
        result = esp_cam_ctlr_start(s_dvp.controller);
    }
    if (result == ESP_OK)
    {
        taskENTER_CRITICAL(&s_lock);
        s_dvp.warmup = 2;
        s_dvp.streaming = true;
        taskEXIT_CRITICAL(&s_lock);
    }
    return result;
}

esp_err_t board_camera_dvp_acquire(bsp_camera_frame_t *frame, uint32_t timeout_ms)
{
    if (frame == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    taskENTER_CRITICAL(&s_lock);
    if (!s_dvp.streaming || s_dvp.acquiring || s_dvp.borrowed != NULL)
    {
        taskEXIT_CRITICAL(&s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    s_dvp.acquiring = true;
    taskEXIT_CRITICAL(&s_lock);

    *frame = (bsp_camera_frame_t)
    {
        0
    };
    camera_dma_frame_t next = {0};
    esp_err_t result = ESP_ERR_TIMEOUT;
    if (xQueueReceive(s_dvp.ready, &next, pdMS_TO_TICKS(timeout_ms)) == pdTRUE &&
            next.buffer != NULL)
    {
        if (s_dvp.warmup || next.size < CAMERA_BYTES ||
                memcmp(_camera_tail(next.buffer), s_tail, sizeof(s_tail)) == 0)
        {
            if (s_dvp.warmup)
            {
                --s_dvp.warmup;
            }
            result = _camera_recycle(next.buffer);
            if (result == ESP_OK)
            {
                result = ESP_ERR_TIMEOUT;
            }
        }
        else
        {
            result = ESP_OK;
        }
    }

    taskENTER_CRITICAL(&s_lock);
    s_dvp.acquiring = false;
    if (!s_dvp.streaming)
    {
        result = ESP_ERR_INVALID_STATE;
    }
    if (result == ESP_OK)
    {
        s_dvp.borrowed = next.buffer;
        *frame = (bsp_camera_frame_t)
        {
            .data = next.buffer,
            .size = CAMERA_BYTES,
            .width = BOARD_CAMERA_WIDTH,
            .height = BOARD_CAMERA_HEIGHT,
            .stride = CAMERA_STRIDE,
            .pixel_format = BSP_CAMERA_PIXEL_FORMAT_UYVY,
            .sequence = ++s_dvp.sequence,
        };
    }
    taskEXIT_CRITICAL(&s_lock);
    return result;
}

esp_err_t board_camera_dvp_release(bsp_camera_frame_t *frame)
{
    if (frame == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    taskENTER_CRITICAL(&s_lock);
    if (s_dvp.borrowed == NULL)
    {
        taskEXIT_CRITICAL(&s_lock);
        return ESP_ERR_INVALID_STATE;
    }
    if (frame->data != s_dvp.borrowed || frame->sequence != s_dvp.sequence)
    {
        taskEXIT_CRITICAL(&s_lock);
        return ESP_ERR_INVALID_ARG;
    }
    s_dvp.borrowed = NULL;
    s_dvp.acquiring = true;
    taskEXIT_CRITICAL(&s_lock);

    esp_err_t result = _camera_recycle(frame->data);
    *frame = (bsp_camera_frame_t)
    {
        0
    };
    taskENTER_CRITICAL(&s_lock);
    s_dvp.acquiring = false;
    taskEXIT_CRITICAL(&s_lock);
    return result;
}

esp_err_t board_camera_dvp_stop(void)
{
    if (s_dvp.controller == NULL)
    {
        return ESP_OK;
    }
    taskENTER_CRITICAL(&s_lock);
    bool wake = s_dvp.streaming && s_dvp.acquiring;
    s_dvp.streaming = false;
    taskEXIT_CRITICAL(&s_lock);
    if (wake)
    {
        const camera_dma_frame_t cancel = {0};
        (void)xQueueSend(s_dvp.ready, &cancel, 0);
    }
    TickType_t start = xTaskGetTickCount();
    for (;;)
    {
        taskENTER_CRITICAL(&s_lock);
        bool busy = s_dvp.acquiring || s_dvp.borrowed != NULL;
        taskEXIT_CRITICAL(&s_lock);
        if (!busy)
        {
            break;
        }
        if (xTaskGetTickCount() - start >= pdMS_TO_TICKS(CAMERA_STOP_MS))
        {
            return ESP_ERR_TIMEOUT;
        }
        vTaskDelay(1);
    }

    if (s_dvp.started)
    {
        esp_err_t result = esp_cam_ctlr_stop(s_dvp.controller);
        if (result != ESP_OK)
        {
            return result;
        }
        s_dvp.started = false;
    }
    if (s_dvp.enabled)
    {
        esp_err_t result = esp_cam_ctlr_disable(s_dvp.controller);
        if (result != ESP_OK)
        {
            return result;
        }
        s_dvp.enabled = false;
    }
    esp_err_t result = esp_cam_ctlr_del(s_dvp.controller);
    if (result != ESP_OK)
    {
        return result;
    }
    s_dvp.controller = NULL;
    for (size_t i = 0; i < CAMERA_BUFFERS; ++i)
    {
        heap_caps_free(s_dvp.buffers[i]);
        s_dvp.buffers[i] = NULL;
    }
    if (s_dvp.free != NULL)
    {
        vQueueDelete(s_dvp.free);
        s_dvp.free = NULL;
    }
    if (s_dvp.ready != NULL)
    {
        vQueueDelete(s_dvp.ready);
        s_dvp.ready = NULL;
    }
    return ESP_OK;
}
