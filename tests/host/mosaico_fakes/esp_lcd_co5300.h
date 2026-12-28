#pragma once
#include "esp_lcd_sh8601.h"

typedef sh8601_lcd_init_cmd_t co5300_lcd_init_cmd_t;
typedef sh8601_vendor_config_t co5300_vendor_config_t;

#define CO5300_PANEL_BUS_QSPI_CONFIG(clk, d0, d1, d2, d3, size) \
    ((spi_bus_config_t){.sclk_io_num = (clk), .mosi_io_num = (d0), \
                       .miso_io_num = (d1), .quadwp_io_num = (d2), \
                       .quadhd_io_num = (d3), .max_transfer_sz = (size)})
#define CO5300_PANEL_IO_QSPI_CONFIG(cs, callback, context) \
    ((esp_lcd_panel_io_spi_config_t){.cs_gpio_num = (cs)})

esp_err_t esp_lcd_new_panel_co5300(esp_lcd_panel_io_handle_t io,
                                   const esp_lcd_panel_dev_config_t *config,
                                   esp_lcd_panel_handle_t *panel);
esp_err_t esp_lcd_panel_co5300_set_brightness(esp_lcd_panel_handle_t panel, uint8_t percent);
