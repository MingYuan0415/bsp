#ifndef __INPUT_FAKE_FREERTOS_H__
#define __INPUT_FAKE_FREERTOS_H__
#include <stdint.h>
#include <pthread.h>
#include <semaphore.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef pthread_mutex_t portMUX_TYPE;
typedef pthread_t *TaskHandle_t;
#define portMUX_INITIALIZER_UNLOCKED PTHREAD_MUTEX_INITIALIZER
#define taskENTER_CRITICAL(mux) pthread_mutex_lock(mux)
#define taskEXIT_CRITICAL(mux) pthread_mutex_unlock(mux)
#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY UINT32_MAX
#define CONFIG_MAIN_PROJECT_TASK_CORE_ID 0

TaskHandle_t xTaskGetCurrentTaskHandle(void);
BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, int stack,
                                   void *arg, int priority, TaskHandle_t *task, int core);
void xTaskNotifyGive(TaskHandle_t task);
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks);
void vTaskSuspend(TaskHandle_t task);
void vTaskDelete(TaskHandle_t task);

#ifdef __cplusplus
}
#endif

#endif /* __INPUT_FAKE_FREERTOS_H__ */
