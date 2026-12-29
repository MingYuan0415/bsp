#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bsp_hal.h"
#include "board_display_profile.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_io_spi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_touch_cst9220.h"
#include "mosaico_display.h"

static i2c_master_bus_handle_t s_expect_bus;
static int s_expect_clk, s_expect_reset;
static bool s_expect_fail_touch;
static bool s_bus_live, s_spi_io_live, s_touch_io_live;
static bool s_panel_live, s_touch_live;
static bool s_visible, s_irq, s_fail_irq, s_fail_panel_off, s_wrote;
static bool s_panel_sleeping;
static bool s_fail_sleep_command;
static uint8_t s_percent;

void mosaico_display_expect(void *bus, int clk, int reset, bool fail_touch)
{
    s_expect_bus = bus;
    s_expect_clk = clk;
    s_expect_reset = reset;
    s_expect_fail_touch = fail_touch;
    s_fail_irq = false;
    s_fail_panel_off = false;
    s_visible = false;
    s_irq = false;
    s_wrote = false;
    s_percent = 0;
    s_panel_sleeping = false;
    s_fail_sleep_command = false;
}

esp_err_t spi_bus_initialize(spi_host_device_t host,
                             const spi_bus_config_t *bus_config,
                             int dma_channel)
{
    assert(host == SPI3_HOST && bus_config != NULL);
    assert(dma_channel == SPI_DMA_CH_AUTO && !s_bus_live);
    assert(bus_config->sclk_io_num == s_expect_clk);
    assert(bus_config->mosi_io_num == GPIO_NUM_36);
    assert(bus_config->miso_io_num == GPIO_NUM_51);
    assert(bus_config->quadwp_io_num == GPIO_NUM_35);
    assert(bus_config->quadhd_io_num == GPIO_NUM_9);
    assert(bus_config->max_transfer_sz == (int)(BOARD_LCD_HOR_RES *
            BOARD_LCD_SPI_MAX_TRANSFER_LINES * (BOARD_LCD_BITS_PER_PIXEL / 8U)));
    s_bus_live = true;
    return ESP_OK;
}

esp_err_t spi_bus_free(spi_host_device_t host)
{
    assert(host == SPI3_HOST && s_bus_live);
    assert(!s_spi_io_live && !s_touch_io_live && !s_panel_live && !s_touch_live);
    s_bus_live = false;
    return ESP_OK;
}

esp_err_t esp_lcd_new_panel_io_spi(spi_host_device_t host,
                                   const esp_lcd_panel_io_spi_config_t *config,
                                   esp_lcd_panel_io_handle_t *out_io)
{
    assert(host == SPI3_HOST && s_bus_live && config != NULL);
    assert(config->cs_gpio_num == GPIO_NUM_50);
    assert(config->pclk_hz == BOARD_LCD_SPI_CLOCK_HZ);
    assert(config->trans_queue_depth == (int)BOARD_LCD_SPI_TRANS_QUEUE_DEPTH);
    assert(config->flags.psram_dma_direct == BOARD_LCD_PSRAM_DMA_DIRECT);
    assert(out_io != NULL && !s_spi_io_live);
    *out_io = &s_spi_io_live;
    s_spi_io_live = true;
    return ESP_OK;
}

esp_err_t esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io,
                                    int command,
                                    const void *param,
                                    size_t param_size)
{
    assert(io == &s_spi_io_live && s_spi_io_live && s_panel_live);
    assert(param == NULL && param_size == 0);
    assert(!s_visible && !s_irq);
    if (s_fail_sleep_command)
    {
        s_fail_sleep_command = false;
        return ESP_FAIL;
    }
    if (command == 0x02001000)
    {
        s_panel_sleeping = true;
        return ESP_OK;
    }
    if (command == 0x02001100)
    {
        s_panel_sleeping = false;
        return ESP_OK;
    }
    assert(false);
    return ESP_ERR_INVALID_ARG;
}

esp_err_t esp_lcd_new_panel_co5300(esp_lcd_panel_io_handle_t io,
                                   const esp_lcd_panel_dev_config_t *config,
                                   esp_lcd_panel_handle_t *panel)
{
    const co5300_vendor_config_t *vendor;
    assert(io == &s_spi_io_live && s_spi_io_live);
    assert(config != NULL && config->reset_gpio_num == s_expect_reset);
    assert(config->rgb_ele_order == LCD_RGB_ELEMENT_ORDER_RGB);
    assert(config->bits_per_pixel == (int)BOARD_LCD_BITS_PER_PIXEL);
    assert(config->vendor_config != NULL && panel != NULL && !s_panel_live);
    vendor = config->vendor_config;
    assert(vendor->init_cmds != NULL && vendor->init_cmds_size > 0U);
    assert(vendor->init_cmds[vendor->init_cmds_size - 1].cmd == 0x28);
    assert(vendor->flags.use_qspi_interface != 0U);
    *panel = &s_panel_live;
    s_panel_live = true;
    return ESP_OK;
}

esp_err_t esp_lcd_panel_reset(esp_lcd_panel_handle_t panel)
{
    assert(panel == &s_panel_live && s_panel_live);
    return ESP_OK;
}

esp_err_t esp_lcd_panel_init(esp_lcd_panel_handle_t panel)
{
    assert(panel == &s_panel_live && s_panel_live);
    return ESP_OK;
}

esp_err_t esp_lcd_panel_co5300_set_brightness(esp_lcd_panel_handle_t panel, uint8_t percent)
{
    assert(panel == &s_panel_live && s_panel_live && percent <= 100U && !s_panel_sleeping);
    s_percent = percent;
    s_wrote = true;
    return ESP_OK;
}

esp_err_t esp_lcd_panel_disp_on_off(esp_lcd_panel_handle_t panel, bool on)
{
    assert(panel == &s_panel_live && s_panel_live && !s_panel_sleeping);
    if (!on && s_fail_panel_off)
    {
        s_fail_panel_off = false;
        return ESP_FAIL;
    }
    s_visible = on;
    return ESP_OK;
}

esp_err_t esp_lcd_new_panel_io_i2c(void *bus,
                                   const esp_lcd_panel_io_i2c_config_t *config,
                                   esp_lcd_panel_io_handle_t *io)
{
    assert(bus == s_expect_bus && config != NULL);
    assert(config->scl_speed_hz == 400000 && config->transaction_timeout_ms == 100);
    assert(io != NULL && !s_touch_io_live);
    *io = &s_touch_io_live;
    s_touch_io_live = true;
    return ESP_OK;
}

esp_err_t esp_lcd_touch_new_i2c_cst9220(esp_lcd_panel_io_handle_t io,
                                        const esp_lcd_touch_config_t *config,
                                        esp_lcd_touch_handle_t *out_touch)
{
    assert(io == &s_touch_io_live && s_touch_io_live && config != NULL);
    assert(config->x_max == (int)(BOARD_LCD_HOR_RES - 1U));
    assert(config->y_max == (int)(BOARD_LCD_VER_RES - 1U));
    assert(config->rst_gpio_num == GPIO_NUM_NC);
    assert(config->int_gpio_num == GPIO_NUM_6);
    assert(out_touch != NULL && !s_touch_live);
    if (s_expect_fail_touch)
    {
        return ESP_ERR_TIMEOUT;
    }
    *out_touch = &s_touch_live;
    s_touch_live = true;
    return ESP_OK;
}

esp_err_t esp_lcd_touch_del(esp_lcd_touch_handle_t touch)
{
    assert(touch == &s_touch_live && s_touch_live && s_touch_io_live);
    s_touch_live = false;
    return ESP_OK;
}

esp_err_t esp_lcd_panel_del(esp_lcd_panel_handle_t panel)
{
    assert(panel == &s_panel_live && s_panel_live && s_spi_io_live);
    s_panel_live = false;
    s_visible = false;
    s_panel_sleeping = false;
    return ESP_OK;
}

esp_err_t esp_lcd_panel_io_del(esp_lcd_panel_io_handle_t io)
{
    if (io == &s_spi_io_live)
    {
        assert(s_spi_io_live && !s_panel_live);
        s_spi_io_live = false;
        return ESP_OK;
    }
    if (io == &s_touch_io_live)
    {
        assert(s_touch_io_live && !s_touch_live);
        s_touch_io_live = false;
        return ESP_OK;
    }
    assert(false);
    return ESP_ERR_INVALID_ARG;
}

int gpio_intr_enable(gpio_num_t gpio_num)
{
    assert(gpio_num == GPIO_NUM_6 && s_panel_live && s_touch_live);
    if (s_fail_irq)
    {
        s_fail_irq = false;
        return ESP_FAIL;
    }
    s_irq = true;
    return ESP_OK;
}

int gpio_intr_disable(gpio_num_t gpio_num)
{
    assert(gpio_num == GPIO_NUM_6 && s_panel_live && s_touch_live);
    s_irq = false;
    return ESP_OK;
}

void mosaico_display_test_screen(void)
{
    const bsp_screen_ops_t *ops = bsp_hal_get_screen();
    const bsp_display_port_t *port = bsp_display_get_port();
    assert(ops != NULL && port != NULL);
    assert(port->transport.x_alignment == 4);
    assert(port->panel == &s_panel_live && port->touch == &s_touch_live);
    assert(port->width == BOARD_LCD_HOR_RES && port->height == BOARD_LCD_VER_RES);
    assert(ops->is_available() && ops->is_suspended() && !ops->is_suspend_committed());
    assert(!s_visible && !s_irq && !s_wrote && ops->get_brightness() == UINT8_MAX);
    assert(!s_panel_sleeping);
    assert(ops->resume_prepare() == ESP_OK && ops->is_suspended() && !s_wrote);
    assert(!s_visible && !s_irq);
    assert(!s_panel_sleeping);
    assert(ops->resume_commit() == ESP_OK && s_visible && s_irq && s_percent == 100U);
    assert(!ops->is_suspended() && !s_panel_sleeping);
    s_fail_sleep_command = true;
    assert(ops->suspend() == ESP_FAIL && !s_panel_sleeping);
    assert(ops->is_suspended() && !ops->is_suspend_committed());
    assert(ops->suspend() == ESP_OK && ops->is_suspended() && !s_visible && !s_irq);
    assert(s_panel_sleeping && ops->is_suspend_committed());
    s_fail_sleep_command = true;
    assert(ops->resume_prepare() == ESP_FAIL && s_panel_sleeping);
    assert(ops->is_suspend_committed() && !s_visible && !s_irq);
    assert(ops->resume_prepare() == ESP_OK && !s_panel_sleeping &&
           !ops->is_suspend_committed() && !s_visible && !s_irq);
    assert(ops->resume_commit() == ESP_OK && s_visible && s_irq);
    assert(ops->set_brightness(0U) == ESP_OK && ops->get_brightness() == 0U && s_percent == 0U);
    assert(ops->set_brightness_temp(UINT8_MAX) == ESP_OK && s_percent == 100U);
    assert(ops->get_brightness() == 0U);
    assert(ops->suspend() == ESP_OK && ops->set_brightness_temp(0U) == ESP_OK);
    assert(s_panel_sleeping && !s_visible && !s_irq);
    assert(s_percent == 100U && ops->get_brightness() == 0U);
    assert(ops->resume_prepare() == ESP_OK && !s_panel_sleeping &&
           !s_visible && !s_irq);
    assert(ops->resume_commit() == ESP_OK && s_visible && s_irq);
    assert(s_percent == 0U && s_visible && s_irq);
    assert(ops->suspend() == ESP_OK && ops->resume_prepare() == ESP_OK);
    assert(!s_panel_sleeping && !s_visible && !s_irq);
    s_fail_irq = true;
    assert(ops->resume_commit() != ESP_OK && !s_fail_irq);
    assert(!s_visible && !s_irq && ops->is_suspended() && ops->is_suspend_committed());
    assert(ops->resume_prepare() == ESP_OK && ops->resume_commit() == ESP_OK);
    assert(s_visible && s_irq && !s_panel_sleeping);
    s_fail_panel_off = true;
    assert(ops->suspend() != ESP_OK && !s_fail_panel_off && s_irq && s_visible);
    assert(!ops->is_suspended() && !s_panel_sleeping);
    assert(ops->suspend() == ESP_OK && ops->is_suspended() && ops->is_suspend_committed());
    assert(!s_visible && !s_irq && s_panel_sleeping);
}

void mosaico_display_assert_released(void)
{
    assert(!s_bus_live && !s_spi_io_live && !s_touch_io_live);
    assert(!s_panel_live && !s_touch_live && !s_visible && !s_irq);
    assert(!s_panel_sleeping);
}
