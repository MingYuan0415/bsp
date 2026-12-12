#ifndef __SDSPI_FAKE_GPIO_H__
#define __SDSPI_FAKE_GPIO_H__

typedef int gpio_num_t;
#define GPIO_NUM_42 42
int gpio_reset_pin(gpio_num_t pin);

#define GPIO_NUM_NC (-1)
#define GPIO_NUM_1  1
#define GPIO_NUM_2  2
#define GPIO_NUM_3  3

#endif /* __SDSPI_FAKE_GPIO_H__ */
