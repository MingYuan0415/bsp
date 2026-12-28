#ifndef TEST_NAND_FREERTOS_SEMPHR_H
#define TEST_NAND_FREERTOS_SEMPHR_H

#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"

typedef void *SemaphoreHandle_t;

SemaphoreHandle_t xSemaphoreCreateBinary(void);
BaseType_t xSemaphoreTake(SemaphoreHandle_t sem, TickType_t ticks);
BaseType_t xSemaphoreGive(SemaphoreHandle_t sem);
void vSemaphoreDelete(SemaphoreHandle_t sem);

#endif
