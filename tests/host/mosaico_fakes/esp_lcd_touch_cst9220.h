#pragma once
#include "esp_lcd_panel_io.h"
#include "esp_lcd_touch.h"

#define ESP_LCD_TOUCH_IO_I2C_CST9220_CONFIG() ((esp_lcd_panel_io_i2c_config_t){0})

esp_err_t esp_lcd_touch_new_i2c_cst9220(esp_lcd_panel_io_handle_t io,
                                        const esp_lcd_touch_config_t *config, esp_lcd_touch_handle_t *out_touch);
esp_err_t esp_lcd_touch_del(esp_lcd_touch_handle_t touch);
