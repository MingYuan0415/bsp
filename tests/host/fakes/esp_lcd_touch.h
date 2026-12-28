#ifndef __ESP_LCD_TOUCH_H__
#define __ESP_LCD_TOUCH_H__

/** @brief Opaque host-test touch-controller handle. */
typedef void *esp_lcd_touch_handle_t;

typedef struct esp_lcd_touch_config
{
    int x_max;
    int y_max;
    int rst_gpio_num;
    int int_gpio_num;
    struct
    {
        int reset;
        int interrupt;
    } levels;
    struct
    {
        unsigned int swap_xy : 1;
        unsigned int mirror_x : 1;
        unsigned int mirror_y : 1;
    } flags;
} esp_lcd_touch_config_t;

#endif /* __ESP_LCD_TOUCH_H__ */
