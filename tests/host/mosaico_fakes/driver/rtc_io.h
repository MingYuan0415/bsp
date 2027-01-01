#ifndef __DRIVER_RTC_IO_H__
#define __DRIVER_RTC_IO_H__

#include "driver/gpio.h"
#include "esp_err.h"

typedef enum
{
    RTC_GPIO_MODE_INPUT_ONLY = 0,
} rtc_gpio_mode_t;

esp_err_t rtc_gpio_init(gpio_num_t gpio_num);
esp_err_t rtc_gpio_deinit(gpio_num_t gpio_num);
esp_err_t rtc_gpio_set_direction(gpio_num_t gpio_num, rtc_gpio_mode_t mode);
esp_err_t rtc_gpio_pullup_en(gpio_num_t gpio_num);
esp_err_t rtc_gpio_wakeup_enable(gpio_num_t gpio_num, int intr_type);
esp_err_t rtc_gpio_wakeup_disable(gpio_num_t gpio_num);
int rtc_gpio_get_level(gpio_num_t gpio_num);
esp_err_t rtc_gpio_hold_dis(gpio_num_t gpio_num);

#endif /* __DRIVER_RTC_IO_H__ */
