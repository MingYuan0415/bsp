#ifndef __INPUT_FAKE_SEMPHR_H__
#define __INPUT_FAKE_SEMPHR_H__
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef sem_t *SemaphoreHandle_t;
SemaphoreHandle_t xSemaphoreCreateBinary(void);
void vSemaphoreDelete(SemaphoreHandle_t semaphore);
BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore);
BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks);

#ifdef __cplusplus
}
#endif

#endif /* __INPUT_FAKE_SEMPHR_H__ */
