#include "board_media.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

#define GUARD_STACK_BYTES 4096U

typedef struct board_nand_guard
{
    SemaphoreHandle_t done;
    esp_err_t result;
    bool write;
    bool pending;
} board_nand_guard_t;

/* The marker lives outside the erase area. A partial erase can leave an
 * older, still valid Dhara checkpoint on NAND. Only absence or zero permits
 * a normal mount. */
static esp_err_t _guard_access(bool write, bool pending)
{
    nvs_handle_t handle;
    esp_err_t result = nvs_open("mt_media", write ? NVS_READWRITE : NVS_READONLY, &handle);
    if (result != ESP_OK)
    {
        return !write && result == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : result;
    }
    if (write)
    {
        result = nvs_set_u8(handle, "initializing", pending ? 1U : 0U);
        if (result == ESP_OK)
        {
            result = nvs_commit(handle);
        }
    }
    else
    {
        uint8_t value = 0;
        result = nvs_get_u8(handle, "initializing", &value);
        if (result == ESP_ERR_NVS_NOT_FOUND)
        {
            result = ESP_OK;
        }
        else if (result == ESP_OK && value != 0U)
        {
            result = ESP_ERR_NOT_FOUND;
        }
    }
    nvs_close(handle);
    return result;
}

static void _guard_task(void *arg)
{
    board_nand_guard_t *guard = arg;
    guard->result = _guard_access(guard->write, guard->pending);
    xSemaphoreGive(guard->done);
    vTaskSuspend(NULL);
}

/* File maintenance runs on a PSRAM stack. NOR transactions can disable the
 * cache while the resource partition is mapped, even with PSRAM XIP. The
 * caller retains the storage lock and the request until the worker exits. */
static esp_err_t _guard_run(bool write, bool pending)
{
    board_nand_guard_t guard =
    {
        .done = xSemaphoreCreateBinary(),
        .result = ESP_ERR_NO_MEM,
        .write = write,
        .pending = pending,
    };
    if (guard.done == NULL)
    {
        return ESP_ERR_NO_MEM;
    }
    TaskHandle_t task = NULL;
    if (xTaskCreatePinnedToCoreWithCaps(_guard_task, "nand_guard", GUARD_STACK_BYTES,
                                        &guard, 5U, &task, 0,
                                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) == pdPASS)
    {
        (void)xSemaphoreTake(guard.done, portMAX_DELAY);
        vTaskDeleteWithCaps(task);
    }
    vSemaphoreDelete(guard.done);
    return guard.result;
}

esp_err_t board_nand_check_pending(void)
{
    return _guard_run(false, false);
}

esp_err_t board_nand_set_pending(bool pending)
{
    return _guard_run(true, pending);
}
