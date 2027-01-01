#ifndef __DRIVER_GPIO_H__
#define __DRIVER_GPIO_H__

/** @brief Host-test GPIO number representation. */
typedef int gpio_num_t;

typedef int gpio_mode_t;
#define GPIO_NUM_2 2
#define GPIO_NUM_9 9
#define GPIO_NUM_36 36
#define GPIO_NUM_51 51
#define GPIO_NUM_57 57
#define GPIO_NUM_60 60
#define GPIO_NUM_61 61
#define GPIO_MODE_OUTPUT 2
#define GPIO_MODE_OUTPUT_OD 3
int gpio_set_level(gpio_num_t pin, unsigned level);
int gpio_hold_en(gpio_num_t pin);
int gpio_hold_dis(gpio_num_t pin);

#define GPIO_NUM_NC (-1)
#define GPIO_NUM_0  0
#define GPIO_NUM_1  1
#define GPIO_NUM_34 34
#define GPIO_NUM_48 48
#define GPIO_NUM_53 53
#define GPIO_NUM_4  4
#define GPIO_NUM_5  5
#define GPIO_NUM_6  6
#define GPIO_NUM_7  7
#define GPIO_NUM_11 11
#define GPIO_NUM_12 12
#define GPIO_NUM_13 13
#define GPIO_NUM_21 21

#define GPIO_NUM_8 8
#define GPIO_NUM_20 20
#define GPIO_NUM_23 23
#define GPIO_NUM_26 26
#define GPIO_NUM_27 27
#define GPIO_NUM_28 28
#define GPIO_NUM_29 29
#define GPIO_NUM_35 35
#define GPIO_NUM_49 49
#define GPIO_NUM_50 50
#include <stdint.h>
#define GPIO_MODE_INPUT 1
#define GPIO_PULLUP_ENABLE 1
#define GPIO_PULLDOWN_DISABLE 0
typedef struct
{
    uint64_t pin_bit_mask;
    int mode, pull_up_en, pull_down_en, intr_type;
} gpio_config_t;
int gpio_config(const gpio_config_t *config);
int gpio_reset_pin(gpio_num_t pin);
int gpio_sleep_sel_dis(gpio_num_t pin);
int gpio_pullup_dis(gpio_num_t pin);
#define GPIO_INTR_DISABLE 0
#define GPIO_INTR_POSEDGE 1
#define GPIO_INTR_NEGEDGE 2
#define GPIO_INTR_LOW_LEVEL 4
#define GPIO_NUM_43 43

int gpio_get_level(gpio_num_t gpio_num);
int gpio_intr_enable(gpio_num_t gpio_num);
int gpio_intr_disable(gpio_num_t gpio_num);
typedef void (*gpio_isr_t)(void *);
int gpio_isr_handler_add(gpio_num_t pin, gpio_isr_t handler, void *arg);
int gpio_isr_handler_remove(gpio_num_t pin);
int gpio_install_isr_service(int flags);

#endif /* __DRIVER_GPIO_H__ */
