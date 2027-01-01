#ifndef __ESP_SLEEP_H__
#define __ESP_SLEEP_H__

#include <stdint.h>
#include "esp_err.h"

#ifndef BIT
    #define BIT(nr) (1UL << (nr))
#endif

typedef enum
{
    ESP_SLEEP_WAKEUP_ALL = 1,
    ESP_SLEEP_WAKEUP_ULP = 6,
} esp_sleep_source_t;

esp_err_t esp_sleep_enable_ulp_wakeup(void);
esp_err_t esp_sleep_disable_wakeup_source(esp_sleep_source_t source);
uint64_t esp_sleep_get_ext1_wakeup_status(void);
uint32_t esp_sleep_get_wakeup_causes(void);

#endif /* __ESP_SLEEP_H__ */
