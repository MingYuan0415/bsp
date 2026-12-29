/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 * SPDX-License-Identifier: Apache-2.0
 *
 * Adapted the ESP-Mosaico CO5300 init sequence to defer the first
 * visible frame until the UI commits display startup.
 */
#define DBG_TAG "mosaico_lcd"
#include "mt_log.h"

#include "board_init.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch_cst9220.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define LCD_HOST SPI3_HOST
#define TOUCH_INT GPIO_NUM_6

static bsp_display_port_t s_port;
static bool s_bus;
static bool s_visible;
static bool s_irq;
static bool s_panel_asleep;
static uint8_t s_brightness = UINT8_MAX;
static uint8_t s_requested = UINT8_MAX;

static const co5300_lcd_init_cmd_t s_init[] =
{
    {0x11, NULL, 0, 600},
    {0xfe, (uint8_t[]){0x20}, 1, 0},
    {0x19, (uint8_t[]){0x10}, 1, 0},
    {0x1c, (uint8_t[]){0xa0}, 1, 0},
    {0xfe, (uint8_t[]){0x00}, 1, 0},
    {0xc4, (uint8_t[]){0x80}, 1, 0},
    {0x3a, (uint8_t[]){0x55}, 1, 0},
#if BOARD_LCD_TE_SYNC
    {0x35, (uint8_t[]){0x00}, 1, 0},
#endif
    {0x53, (uint8_t[]){0x20}, 1, 0},
    {0x51, (uint8_t[]){0x00}, 1, 0},
    {0x63, (uint8_t[]){0xff}, 1, 0},
    {0x2a, (uint8_t[]){0, 0, 1, 0xdf}, 4, 0},
    {0x2b, (uint8_t[]){0, 0, 1, 0xdf}, 4, 0},
    {0x29, NULL, 0, 600},
    {0x28, NULL, 0, 0},
};

static bool _display_available(void)
{
    return s_port.panel != NULL && s_port.touch != NULL;
}

static bool _display_suspended(void)
{
    return !s_visible && !s_irq;
}

static bool _display_suspend_committed(void)
{
    return _display_suspended() && s_panel_asleep;
}

static uint8_t _display_brightness(void)
{
    return s_brightness;
}

static esp_err_t _display_write_brightness(uint8_t value)
{
    uint8_t percent = (uint8_t)((value * 100U + 254U) / 255U);
    return esp_lcd_panel_co5300_set_brightness(s_port.panel, percent);
}

static esp_err_t _display_temp(uint8_t value)
{
    esp_err_t result = s_visible ? _display_write_brightness(value) : ESP_OK;
    if (result == ESP_OK)
    {
        s_requested = value;
    }
    return result;
}

static esp_err_t _display_set_brightness(uint8_t value)
{
    esp_err_t result = _display_temp(value);
    if (result == ESP_OK)
    {
        s_brightness = value;
    }
    return result;
}

/* GPIO60 also powers both expansion connectors. Use normal sleep: the
 * driver's deep standby path resets the panel and replays its init table. */
static esp_err_t _panel_sleep(bool sleep)
{
    if (s_panel_asleep == sleep)
    {
        return ESP_OK;
    }
    const int command = (0x02 << 24) | ((sleep ? 0x10 : 0x11) << 8);
    esp_err_t result = esp_lcd_panel_io_tx_param(s_port.panel_io, command, NULL, 0);
    if (result == ESP_OK)
    {
        s_panel_asleep = sleep;
        vTaskDelay(pdMS_TO_TICKS(120));
    }
    return result;
}

static esp_err_t _display_suspend(void)
{
    if (!_display_available())
    {
        return ESP_ERR_INVALID_STATE;
    }
    /* CST9220 shares reset with the panel. Gate its IRQ during screen-off. */
    if (s_irq)
    {
        esp_err_t result = gpio_intr_disable(TOUCH_INT);
        if (result != ESP_OK)
        {
            return result;
        }
        s_irq = false;
    }
    if (s_visible)
    {
        esp_err_t result = esp_lcd_panel_disp_on_off(s_port.panel, false);
        if (result != ESP_OK)
        {
            s_irq = gpio_intr_enable(TOUCH_INT) == ESP_OK;
            return result;
        }
        s_visible = false;
    }
    return _panel_sleep(true);
}

static esp_err_t _display_prepare(void)
{
    return _display_available() ? _panel_sleep(false) : ESP_ERR_INVALID_STATE;
}

static esp_err_t _display_commit(void)
{
    esp_err_t result = _display_prepare();
    if (result != ESP_OK)
    {
        return result;
    }
    result = _display_write_brightness(s_requested);
    if (result == ESP_OK && !s_visible)
    {
        result = esp_lcd_panel_disp_on_off(s_port.panel, true);
        s_visible = result == ESP_OK;
    }
    if (result == ESP_OK && !s_irq)
    {
        result = gpio_intr_enable(TOUCH_INT);
        s_irq = result == ESP_OK;
        if (result != ESP_OK)
        {
            (void)_display_suspend();
        }
    }
    return result;
}

static esp_err_t _display_enabled(bool enabled)
{
    return enabled ? _display_commit() : _display_suspend();
}

static const bsp_screen_ops_t s_screen =
{
    .is_available = _display_available,
    .suspend = _display_suspend,
    .resume_prepare = _display_prepare,
    .resume_commit = _display_commit,
    .is_suspended = _display_suspended,
    .is_suspend_committed = _display_suspend_committed,
    .set_brightness = _display_set_brightness,
    .set_brightness_temp = _display_temp,
    .get_brightness = _display_brightness,
    .set_enabled = _display_enabled,
    .set_power = _display_enabled,
};

esp_err_t board_display_init(const board_revision_t *revision, i2c_master_bus_handle_t bus)
{
    s_brightness = UINT8_MAX;
    s_requested = UINT8_MAX;
    s_panel_asleep = false;
    s_port = (bsp_display_port_t)
    {
        .width = BOARD_LCD_HOR_RES,
        .height = BOARD_LCD_VER_RES,
        .transport =
        {
            .kind = BSP_DISPLAY_TRANSPORT_QSPI,
            .clock_hz = BOARD_LCD_SPI_CLOCK_HZ,
            .max_transfer_lines = BOARD_LCD_SPI_MAX_TRANSFER_LINES,
            .dma_max_full_lines = BOARD_LCD_DMA_MAX_FULL_LINES,
            .transaction_queue_depth = BOARD_LCD_SPI_TRANS_QUEUE_DEPTH,
            .data_lines = BOARD_LCD_SPI_DATA_LINES,
            .bits_per_pixel = BOARD_LCD_BITS_PER_PIXEL,
            .psram_dma_direct = BOARD_LCD_PSRAM_DMA_DIRECT,
            .x_alignment = 4,
        },
#if BOARD_LCD_TE_SYNC
        .te = {.enabled = true, .gpio_num = GPIO_NUM_43, .intr_type = GPIO_INTR_DISABLE},
#else
        .te = {.gpio_num = GPIO_NUM_NC},
#endif
    };
    const spi_bus_config_t spi = CO5300_PANEL_BUS_QSPI_CONFIG(
                                     revision->lcd_clk, GPIO_NUM_36, GPIO_NUM_51, GPIO_NUM_35, GPIO_NUM_9,
                                     BOARD_LCD_HOR_RES * BOARD_LCD_SPI_MAX_TRANSFER_LINES * 2U);
    esp_err_t result = spi_bus_initialize(LCD_HOST, &spi, SPI_DMA_CH_AUTO);
    if (result != ESP_OK)
    {
        return result;
    }
    s_bus = true;
    esp_lcd_panel_io_spi_config_t io = CO5300_PANEL_IO_QSPI_CONFIG(GPIO_NUM_50, NULL, NULL);
    io.pclk_hz = BOARD_LCD_SPI_CLOCK_HZ;
    io.trans_queue_depth = BOARD_LCD_SPI_TRANS_QUEUE_DEPTH;
    io.flags.psram_dma_direct = BOARD_LCD_PSRAM_DMA_DIRECT;
    result = esp_lcd_new_panel_io_spi(LCD_HOST, &io, &s_port.panel_io);
    if (result != ESP_OK)
    {
        return result;
    }
    const co5300_vendor_config_t vendor =
    {
        .init_cmds = s_init,
        .init_cmds_size = sizeof(s_init) / sizeof(s_init[0]),
        .flags.use_qspi_interface = true,
    };
    const esp_lcd_panel_dev_config_t panel =
    {
        .reset_gpio_num = revision->lcd_rst,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = BOARD_LCD_BITS_PER_PIXEL,
        .vendor_config = (void *)&vendor,
    };
    result = esp_lcd_new_panel_co5300(s_port.panel_io, &panel, &s_port.panel);
    if (result == ESP_OK)
    {
        result = esp_lcd_panel_reset(s_port.panel);
    }
    if (result == ESP_OK)
    {
        result = esp_lcd_panel_init(s_port.panel);
    }
    /* Sleep Out relies on retained panel state. Keep the shared LCD/touch
     * reset and the idle QSPI chip select deasserted during light sleep. */
    if (result == ESP_OK)
    {
        result = gpio_sleep_sel_dis(revision->lcd_rst);
    }
    if (result == ESP_OK)
    {
        result = gpio_sleep_sel_dis(io.cs_gpio_num);
    }
    if (result != ESP_OK)
    {
        return result;
    }
    esp_lcd_panel_io_i2c_config_t touch_io = ESP_LCD_TOUCH_IO_I2C_CST9220_CONFIG();
    touch_io.scl_speed_hz = 400000;
    touch_io.transaction_timeout_ms = 100;
    result = esp_lcd_new_panel_io_i2c(bus, &touch_io, &s_port.touch_io);
    if (result != ESP_OK)
    {
        return result;
    }
    const esp_lcd_touch_config_t touch =
    {
        .x_max = BOARD_LCD_HOR_RES - 1U,
        .y_max = BOARD_LCD_VER_RES - 1U,
        .rst_gpio_num = GPIO_NUM_NC,
        .int_gpio_num = TOUCH_INT,
    };
    result = esp_lcd_touch_new_i2c_cst9220(s_port.touch_io, &touch, &s_port.touch);
    if (result == ESP_OK)
    {
        result = bsp_display_set_port(&s_port);
    }
    if (result == ESP_OK)
    {
        result = bsp_hal_register_screen(&s_screen);
    }
    return result;
}

esp_err_t board_display_deinit(void)
{
    esp_err_t result = ESP_OK;
    if (s_port.touch)
    {
        result = esp_lcd_touch_del(s_port.touch);
        if (result != ESP_OK)
        {
            return result;
        }
        s_port.touch = NULL;
        s_irq = false;
    }
    if (s_port.touch_io)
    {
        result = esp_lcd_panel_io_del(s_port.touch_io);
        if (result != ESP_OK)
        {
            return result;
        }
        s_port.touch_io = NULL;
    }
    if (s_port.panel)
    {
        result = esp_lcd_panel_del(s_port.panel);
        if (result != ESP_OK)
        {
            return result;
        }
        s_port.panel = NULL;
        s_visible = false;
        s_panel_asleep = false;
    }
    if (s_port.panel_io)
    {
        result = esp_lcd_panel_io_del(s_port.panel_io);
        if (result != ESP_OK)
        {
            return result;
        }
        s_port.panel_io = NULL;
    }
    if (s_bus)
    {
        result = spi_bus_free(LCD_HOST);
        s_bus = result != ESP_OK;
    }
    return result;
}
