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
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define LCD_HOST SPI3_HOST
#define LCD_TE GPIO_NUM_43
#define TOUCH_INT GPIO_NUM_6

static bsp_display_port_t s_port;
static bool s_bus;
static bool s_visible;
static bool s_irq;
static bool s_panel_asleep;
static uint8_t s_brightness = UINT8_MAX;
static uint8_t s_requested = UINT8_MAX;

#if BOARD_LCD_TE_SYNC
/* TEON mode 0 is high during vertical blanking. Its falling edge marks
 * row zero. Keep all time and GPIO ownership here, including during sleep. */
#define LCD_TE_MIN_PERIOD_US 15000
#define LCD_TE_MAX_PERIOD_US 19000
#define LCD_TE_BLANK_US 550
#define LCD_TE_SCAN_MARGIN_US 80
#define LCD_TE_DISPATCH_MARGIN_US 200
#define LCD_TE_TIMEOUT_US 24000

static portMUX_TYPE s_te_lock = portMUX_INITIALIZER_UNLOCKED;
static int64_t s_te_edge_us;
static int32_t s_te_period_us;
static bool s_te_configured;
static bool s_te_attached;
static bool s_te_missing;

static void _display_te_edge(void *arg)
{
    (void)arg;
    const int64_t now = esp_timer_get_time();
    taskENTER_CRITICAL_ISR(&s_te_lock);
    const int64_t interval = now - s_te_edge_us;
    /* Reject extra edges within a scan. A gap across Sleep In establishes
     * a new phase without changing the estimated refresh period. */
    if (s_te_edge_us == 0 || interval >= LCD_TE_MIN_PERIOD_US)
    {
        if (s_te_edge_us != 0 && interval <= LCD_TE_MAX_PERIOD_US)
        {
            /* Even a nominal 60 Hz period can miss a narrow column's
             * window. Seed the filter with the first complete scan. */
            s_te_period_us = s_te_period_us == 0 ? (int32_t)interval :
                             (s_te_period_us * 7 + (int32_t)interval + 4) / 8;
        }
        s_te_edge_us = now;
    }
    taskEXIT_CRITICAL_ISR(&s_te_lock);
}

static esp_err_t _display_te_attach(void)
{
    s_te_missing = false;
    taskENTER_CRITICAL(&s_te_lock);
    s_te_edge_us = 0;
    s_te_period_us = 0;
    taskEXIT_CRITICAL(&s_te_lock);
    if (s_te_attached)
    {
        return ESP_OK;
    }

    const gpio_config_t cfg =
    {
        .pin_bit_mask = 1ULL << LCD_TE,
        .mode = GPIO_MODE_INPUT,
        .intr_type = s_port.te.intr_type,
    };
    esp_err_t result = gpio_config(&cfg);
    if (result != ESP_OK)
    {
        return result;
    }
    s_te_configured = true;
    /* Touch normally installs the shared service before display commit. */
    result = gpio_isr_handler_add(LCD_TE, _display_te_edge, NULL);
    if (result == ESP_ERR_INVALID_STATE)
    {
        result = gpio_install_isr_service(0);
        if (result == ESP_OK || result == ESP_ERR_INVALID_STATE)
        {
            result = gpio_isr_handler_add(LCD_TE, _display_te_edge, NULL);
        }
    }
    s_te_attached = result == ESP_OK;
    if (s_te_attached)
    {
        LOG_I("TE sync on GPIO%d, QSPI %u MHz, queue %u", LCD_TE,
              BOARD_LCD_SPI_CLOCK_HZ / 1000000U, BOARD_LCD_SPI_TRANS_QUEUE_DEPTH);
    }
    return result;
}

static int32_t _display_te_delay_us(int32_t phase, int32_t period, int32_t wire_us,
                                    uint16_t y_start, uint16_t y_end, int32_t *window_us)
{
    /* Both scanout and RAMWR advance top to bottom. Keep the write between
     * the same two scans at both ends of the rectangle. A narrow write can
     * catch the scanner, whereas a full frame takes longer than one scan. */
    const int32_t scan_us = period - LCD_TE_BLANK_US;
    const int32_t first = scan_us * y_start / (int32_t)BOARD_LCD_VER_RES;
    const int32_t last = scan_us * y_end / (int32_t)BOARD_LCD_VER_RES - wire_us;
    const int32_t earliest = (first > last ? first : last) + LCD_TE_SCAN_MARGIN_US;
    /* Reserve command dispatch time plus 5% for gaps between DMA segments. */
    const int32_t latest = (first < last ? first : last) + period -
                           LCD_TE_DISPATCH_MARGIN_US - wire_us / 20;
    *window_us = latest - earliest;
    /* The available interval can straddle the start of the next scan. */
    if (phase < earliest)
    {
        phase += period;
    }
    return phase <= latest ? 0 : earliest + period - phase;
}

static void _display_wait_for_window(uint16_t width, uint16_t y_start, uint16_t y_end)
{
    if (!s_visible)
    {
        return;
    }
    const uint32_t bits_per_us = BOARD_LCD_SPI_CLOCK_HZ / 1000000U * BOARD_LCD_SPI_DATA_LINES;
    const uint32_t bits = (uint32_t)width * (y_end - y_start) * BOARD_LCD_BITS_PER_PIXEL;
    const int32_t wire_us = (int32_t)((bits + bits_per_us - 1U) / bits_per_us);
    const int64_t started = esp_timer_get_time();
    for (;;)
    {
        int32_t delay_us = 0;
        int32_t window_us = 0;
        taskENTER_CRITICAL(&s_te_lock);
        const int64_t edge = s_te_edge_us;
        const int32_t period = s_te_period_us;
        taskEXIT_CRITICAL(&s_te_lock);
        const int64_t now = esp_timer_get_time();
        const int64_t phase = now - edge;
        const bool recent = edge != 0 && phase < LCD_TE_MAX_PERIOD_US;
        const bool fresh = recent && phase < period;
        if (fresh)
        {
            s_te_missing = false;
            delay_us = _display_te_delay_us((int32_t)phase, period, wire_us,
                                            y_start, y_end, &window_us);
            if (delay_us == 0)
            {
                return;
            }
        }
        else if (s_te_missing && !recent)
        {
            return;
        }
        /* The first visible write may wait for an edge, one complete
         * scan to measure the period, and then its own row window. */
        const int32_t timeout_us = recent ? 3 * LCD_TE_MAX_PERIOD_US : LCD_TE_TIMEOUT_US;
        const int64_t remaining_us = timeout_us - (now - started);
        if (remaining_us <= 0)
        {
            if (!fresh)
            {
                s_te_missing = true;
                LOG_W("TE timeout on GPIO%d, resuming sync on next edge", LCD_TE);
            }
            else
            {
                LOG_W("TE window missed for %ux%u", (unsigned)width, (unsigned)(y_end - y_start));
            }
            return;
        }
        /* Tall, narrow regions can have less than one tick of safe time.
         * Only busy-wait their final fraction of a tick. Recheck the edge
         * after sleeping so a preemption cannot authorize a stale window. */
        const int32_t tick_us = 1000000 / configTICK_RATE_HZ;
        if (delay_us > remaining_us)
        {
            delay_us = (int32_t)remaining_us;
        }
        if (delay_us > 0 && delay_us < tick_us && window_us < tick_us)
        {
            esp_rom_delay_us((uint32_t)delay_us);
        }
        else
        {
            vTaskDelay(delay_us > tick_us ? delay_us / tick_us : 1);
        }
    }
}
#endif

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
#if BOARD_LCD_TE_SYNC
    if (!s_visible)
    {
        result = _display_te_attach();
        if (result != ESP_OK)
        {
            return result;
        }
    }
#endif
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
        .outline =
        {
            .active_width_um = BOARD_LCD_ACTIVE_WIDTH_UM,
            .active_height_um = BOARD_LCD_ACTIVE_HEIGHT_UM,
            .corner_radius_um =
            {
                [BSP_DISPLAY_CORNER_TOP_LEFT] = BOARD_LCD_CORNER_RADIUS_UM,
                [BSP_DISPLAY_CORNER_TOP_RIGHT] = BOARD_LCD_CORNER_RADIUS_UM,
                [BSP_DISPLAY_CORNER_BOTTOM_LEFT] = BOARD_LCD_CORNER_RADIUS_UM,
                [BSP_DISPLAY_CORNER_BOTTOM_RIGHT] = BOARD_LCD_CORNER_RADIUS_UM,
            },
            .corner_radius_tolerance_um = BOARD_LCD_CORNER_TOLERANCE_UM,
        },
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
            .y_alignment = 2,
        },
#if BOARD_LCD_TE_SYNC
        .te =
        {
            .enabled = true,
            .gpio_num = LCD_TE,
            .intr_type = GPIO_INTR_NEGEDGE,
            .wait_for_window = _display_wait_for_window,
        },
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
#if BOARD_LCD_TE_SYNC
    if (s_te_attached)
    {
        result = gpio_isr_handler_remove(LCD_TE);
        if (result != ESP_OK)
        {
            return result;
        }
        s_te_attached = false;
    }
    if (s_te_configured)
    {
        result = gpio_reset_pin(LCD_TE);
        if (result != ESP_OK)
        {
            return result;
        }
        s_te_configured = false;
    }
#endif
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
