#ifndef __FREERTOS_QUEUE_H__
#define __FREERTOS_QUEUE_H__

#include "freertos/FreeRTOS.h"

typedef void *QueueHandle_t;
typedef int BaseType_t;

#define pdTRUE 1
#define pdFALSE 0
#define pdPASS 1

QueueHandle_t xQueueCreate(unsigned length, unsigned size);
void vQueueDelete(QueueHandle_t);
BaseType_t xQueueSend(QueueHandle_t, const void *, TickType_t);
BaseType_t xQueueReceive(QueueHandle_t, void *, TickType_t);
BaseType_t xQueueReceiveFromISR(QueueHandle_t, void *, BaseType_t *);
BaseType_t xQueueSendFromISR(QueueHandle_t, const void *, BaseType_t *);

#endif /* __FREERTOS_QUEUE_H__ */
