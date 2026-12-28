#ifndef __AUDIO_FAKE_GPIO_H__
#define __AUDIO_FAKE_GPIO_H__

#include <stdint.h>

#include "esp_err.h"

typedef int gpio_num_t;

#define GPIO_NUM_8  8
#define GPIO_NUM_9  9
#define GPIO_NUM_10 10
#define GPIO_NUM_16 16
#define GPIO_NUM_37 37
#define GPIO_NUM_40 40
#define GPIO_NUM_45 45
#define GPIO_NUM_46 46
#define GPIO_NUM_49 49
#define GPIO_NUM_52 52
#define GPIO_NUM_54 54

typedef struct gpio_config
{
    uint64_t pin_bit_mask;
    int mode;
    int pull_up_en;
    int pull_down_en;
    int intr_type;
} gpio_config_t;

#define GPIO_MODE_OUTPUT       1
#define GPIO_PULLUP_DISABLE    0
#define GPIO_PULLDOWN_DISABLE  0
#define GPIO_INTR_DISABLE      0

esp_err_t gpio_config(const gpio_config_t *config);
esp_err_t gpio_set_level(gpio_num_t gpio, uint32_t level);

#endif /* __AUDIO_FAKE_GPIO_H__ */
