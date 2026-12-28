#ifndef TEST_NAND_FREERTOS_IDF_ADDITIONS_H
#define TEST_NAND_FREERTOS_IDF_ADDITIONS_H

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"

typedef int BaseType_t;
typedef void (*TaskFunction_t)(void *);
typedef void *TaskHandle_t;

#define pdPASS 1
#define pdTRUE 1
#define pdFAIL 0

BaseType_t xTaskCreatePinnedToCoreWithCaps(TaskFunction_t fn, const char *name,
        uint32_t stack_bytes, void *arg, uint32_t priority, TaskHandle_t *handle,
        BaseType_t core_id, uint32_t caps);
void vTaskDeleteWithCaps(TaskHandle_t handle);
void vTaskSuspend(TaskHandle_t handle);

#endif
