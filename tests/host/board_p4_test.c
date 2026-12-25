#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "board_init.h"
#include "board_camera.h"
#include "board_camera_fakes.h"
#include "board_key.h"
#include "board_input_common.h"
#include "board_audio.h"
#include "board_power.h"
#include "board_sdmmc.h"
#include "driver/ledc.h"
#include "esp_lcd_st7796.h"
#include "esp_lcd_touch_ft5x06.h"

static int s_failure = -1;
static unsigned s_audio_calls;
static bool s_bus, s_spi, s_panel, s_panel_io, s_timer, s_channel, s_touch, s_touch_io;
static bool s_fail_irq, s_scan;
static void *s_fail_delete;
static uint32_t s_duty;

const char *esp_err_to_name(esp_err_t error)
{
    (void)error;
    return "error";
}

esp_err_t board_init_stage_gate(board_init_stage_t stage)
{
    return (int)stage == s_failure ? ESP_ERR_TIMEOUT : ESP_OK;
}

esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *config, i2c_master_bus_handle_t *bus)
{
    assert(!s_bus && config->scl_io_num == 8 && config->sda_io_num == 7);
    s_bus = true;
    *bus = &s_bus;
    return ESP_OK;
}

esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t bus)
{
    assert(s_bus && bus == &s_bus && !s_touch_io);
    assert(!board_camera_has_resources());
    s_bus = false;
    return ESP_OK;
}

esp_err_t spi_bus_initialize(spi_host_device_t host, const spi_bus_config_t *bus, int dma)
{
    assert(!s_spi && host == SPI2_HOST && bus->max_transfer_sz == 12800 && dma == SPI_DMA_CH_AUTO);
    s_spi = true;
    return ESP_OK;
}

static esp_err_t _release(bool *resource)
{
    assert(*resource);
    if (s_fail_delete == resource)
    {
        return ESP_FAIL;
    }
    *resource = false;
    return ESP_OK;
}

esp_err_t spi_bus_free(spi_host_device_t host)
{
    assert(host == SPI2_HOST && !s_panel_io);
    return _release(&s_spi);
}

esp_err_t esp_lcd_new_panel_io_spi(spi_host_device_t host, const esp_lcd_panel_io_spi_config_t *config, esp_lcd_panel_io_handle_t *io)
{
    assert(s_spi && host == SPI2_HOST && config->trans_queue_depth == 2);
    s_panel_io = true;
    *io = &s_panel_io;
    return ESP_OK;
}

esp_err_t esp_lcd_new_panel_io_i2c(void *bus, const esp_lcd_panel_io_i2c_config_t *config, esp_lcd_panel_io_handle_t *io)
{
    assert(bus == &s_bus && config->transaction_timeout_ms == 20);
    s_touch_io = true;
    *io = &s_touch_io;
    return ESP_OK;
}

esp_err_t esp_lcd_new_panel_st7796(esp_lcd_panel_io_handle_t io, const esp_lcd_panel_dev_config_t *config, esp_lcd_panel_handle_t *panel)
{
    assert(io == &s_panel_io && config->bits_per_pixel == 16);
    s_panel = true;
    *panel = &s_panel;
    return ESP_OK;
}

esp_err_t esp_lcd_touch_new_i2c_ft5x06(esp_lcd_panel_io_handle_t io, const esp_lcd_touch_config_t *config, esp_lcd_touch_handle_t *touch)
{
    assert(io == &s_touch_io && config->int_gpio_num == 50);
    s_touch = true;
    *touch = &s_touch;
    return ESP_OK;
}

esp_err_t esp_lcd_touch_del(esp_lcd_touch_handle_t touch)
{
    return _release(touch);
}

esp_err_t esp_lcd_panel_io_del(esp_lcd_panel_io_handle_t io)
{
    assert(io == &s_panel_io ? !s_panel : !s_touch);
    return _release(io);
}

esp_err_t esp_lcd_panel_del(esp_lcd_panel_handle_t panel)
{
    return _release(panel);
}

esp_err_t esp_lcd_panel_reset(esp_lcd_panel_handle_t panel)
{
    assert(panel == &s_panel && s_panel);
    return ESP_OK;
}

esp_err_t esp_lcd_panel_init(esp_lcd_panel_handle_t panel)
{
    return esp_lcd_panel_reset(panel);
}

esp_err_t esp_lcd_panel_invert_color(esp_lcd_panel_handle_t panel, bool invert)
{
    assert(invert);
    return esp_lcd_panel_reset(panel);
}

esp_err_t esp_lcd_panel_mirror(esp_lcd_panel_handle_t panel, bool x, bool y)
{
    assert(x && !y);
    return esp_lcd_panel_reset(panel);
}

esp_err_t esp_lcd_panel_disp_on_off(esp_lcd_panel_handle_t panel, bool on)
{
    s_scan = on;
    return esp_lcd_panel_reset(panel);
}

esp_err_t ledc_channel_config(const ledc_channel_config_t *channel)
{
    assert(s_timer && s_channel == channel->deconfigure);
    if (s_channel)
    {
        return _release(&s_channel);
    }
    s_channel = true;
    return ESP_OK;
}

esp_err_t ledc_timer_config(const ledc_timer_config_t *timer)
{
    assert(!s_channel && s_timer == timer->deconfigure);
    if (s_timer)
    {
        return _release(&s_timer);
    }
    s_timer = true;
    return ESP_OK;
}

esp_err_t ledc_timer_pause(int mode, int timer)
{
    assert(mode == 0 && timer == 0 && s_timer);
    return ESP_OK;
}

esp_err_t ledc_update_duty(int mode, int channel)
{
    assert(mode == 0 && channel == 0 && s_channel);
    return ESP_OK;
}

esp_err_t ledc_set_duty(int mode, int channel, uint32_t duty)
{
    s_duty = duty;
    return ledc_update_duty(mode, channel);
}

esp_err_t ledc_stop(int mode, int channel, int level)
{
    return ledc_set_duty(mode, channel, level);
}

int gpio_intr_enable(gpio_num_t pin)
{
    assert(pin == 50);
    return s_fail_irq ? ESP_ERR_TIMEOUT : ESP_OK;
}

int gpio_intr_disable(gpio_num_t pin)
{
    assert(pin == 50);
    return ESP_OK;
}

static int s_power_level;

int gpio_get_level(gpio_num_t pin)
{
    assert(pin == GPIO_NUM_49);
    return s_power_level;
}

esp_err_t board_input_start(void)
{
    return board_init_stage_gate(BOARD_INIT_STAGE_INPUT_TASK);
}

esp_err_t board_input_deinit(void)
{
    return ESP_OK;
}

esp_err_t board_power_init(i2c_master_bus_handle_t bus)
{
    assert(bus == &s_bus);
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t board_power_deinit(void)
{
    return ESP_OK;
}

bool board_power_has_resources(void)
{
    return false;
}

esp_err_t board_power_off(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

bool board_power_is_available(void)
{
    return false;
}

esp_err_t board_power_poll_irq(board_power_irq_snapshot_t *snapshot)
{
    (void)snapshot;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t board_power_get_info(bsp_power_info_t *info)
{
    (void)info;
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t board_audio_init(void *bus)
{
    assert(bus == &s_bus);
    ++s_audio_calls;
    return ESP_FAIL;
}

esp_err_t board_audio_deinit(void)
{
    return ESP_OK;
}

static board_sdmmc_config_t s_config;
static bool s_mounted;
static bool s_fail_release;
static unsigned s_mounts, s_releases;

esp_err_t board_sdmmc_unmount(board_sdmmc_t *device)
{
    assert(device == (board_sdmmc_t *)&s_config);
    s_mounted = false;
    ++s_releases;
    return s_fail_release ? ESP_FAIL : ESP_OK;
}

bool bsp_audio_is_available(void)
{
    assert(false);
    return false;
}

esp_err_t bsp_audio_configure(const bsp_audio_config_t *config)
{
    (void)config;
    assert(false);
    return ESP_FAIL;
}

esp_err_t bsp_audio_start(void)
{
    assert(false);
    return ESP_FAIL;
}

esp_err_t bsp_audio_stop(void)
{
    assert(false);
    return ESP_FAIL;
}

esp_err_t bsp_audio_write(void *data, size_t bytes, size_t *written,
                          uint32_t timeout_ms)
{
    (void)data;
    (void)bytes;
    (void)written;
    (void)timeout_ms;
    assert(false);
    return ESP_FAIL;
}

esp_err_t bsp_audio_read(void *data, size_t bytes, size_t *read,
                         uint32_t timeout_ms)
{
    (void)data;
    (void)bytes;
    (void)read;
    (void)timeout_ms;
    assert(false);
    return ESP_FAIL;
}

esp_err_t bsp_audio_set_volume(uint8_t percent)
{
    (void)percent;
    assert(false);
    return ESP_FAIL;
}

esp_err_t bsp_audio_get_volume(uint8_t *percent)
{
    (void)percent;
    assert(false);
    return ESP_FAIL;
}

esp_err_t bsp_audio_set_mute(bool muted)
{
    (void)muted;
    assert(false);
    return ESP_FAIL;
}

esp_err_t bsp_audio_get_mute(bool *muted)
{
    (void)muted;
    assert(false);
    return ESP_FAIL;
}

esp_err_t bsp_audio_set_pa(bool enabled)
{
    (void)enabled;
    assert(false);
    return ESP_FAIL;
}

void board_sdmmc_config_init(board_sdmmc_config_t *config)
{
    *config = (board_sdmmc_config_t)
    {
        .max_files = 5
    };
}

esp_err_t board_sdmmc_mount(const board_sdmmc_config_t *config, board_sdmmc_t **out_device)
{
    assert(!s_mounted);
    ++s_mounts;
    s_config = *config;
    s_mounted = true;
    *out_device = (board_sdmmc_t *)&s_config;
    return ESP_OK;
}

bool board_sdmmc_is_mounted(const board_sdmmc_t *device)
{
    return device != NULL && s_mounted;
}

const char *board_sdmmc_get_mount_path(const board_sdmmc_t *device)
{
    return board_sdmmc_is_mounted(device) ? s_config.mount_path : NULL;
}

static void _test_sd_policy(void)
{
    const bsp_sd_ops_t *sd = bsp_hal_get_sd();
    assert(sd && !sd->get_mount_point());
    char path[] = "/sdcard";
    bsp_sd_config_t config = {.mount_point = path, .max_files = 5, .allocation_unit_size = 4096};
    assert(sd->mount(&config) == ESP_OK);
    path[1] = 'x';
    assert(sd->mount(&config) == ESP_ERR_INVALID_STATE);
    path[1] = 's';
    config.format_if_mount_failed = true;
    assert(sd->mount(&config) == ESP_OK);
    config.max_files = 6;
    assert(sd->mount(&config) == ESP_ERR_INVALID_STATE);
    config.max_files = 0;
    assert(sd->mount(&config) == ESP_OK);
    config.allocation_unit_size = 512;
    assert(sd->mount(&config) == ESP_ERR_INVALID_STATE && s_mounts == 1);
    s_fail_release = true;
    assert(sd->unmount() == ESP_FAIL && !sd->get_mount_point());
    assert(sd->format(&config) == ESP_ERR_INVALID_STATE);
    config.mount_point = "/1234567890123";
    assert(sd->mount(&config) == ESP_ERR_INVALID_ARG && s_releases == 1);
    config.mount_point = "/a";
    assert(sd->mount(&config) == ESP_FAIL && s_releases == 2);
    s_fail_release = false;
    assert(sd->mount(&config) == ESP_OK && s_mounts == 2 && s_releases == 3);
    assert(sd->unmount() == ESP_OK && sd->unmount() == ESP_OK && s_releases == 4);
}

esp_err_t board_sdmmc_format(board_sdmmc_t *device)
{
    (void)device;
    assert(false);
    return ESP_FAIL;
}

esp_err_t board_sdmmc_get_space(board_sdmmc_t *device, uint64_t *total_bytes,
                                uint64_t *free_bytes)
{
    (void)device;
    (void)total_bytes;
    (void)free_bytes;
    assert(false);
    return ESP_FAIL;
}

static void _assert_empty(void)
{
    assert(!s_bus && !s_spi && !s_panel && !s_panel_io && !s_timer && !s_channel && !s_touch && !s_touch_io);
    assert(!board_camera_has_resources() && bsp_hal_get_camera() == NULL);
}

static bsp_key_event_t s_events[6];
static size_t s_count;

static void _record(bsp_key_t key, bsp_key_event_t event)
{
    assert(key == BSP_KEY_HOME && s_count < 6U);
    s_events[s_count++] = event;
}

static void _test_debounce(void)
{
    board_key_state_t key = {0};
    TickType_t now = UINT32_MAX - 300U;
    board_key_sample(&key, BSP_KEY_HOME, true, now, _record);
    for (int press = 0; press < 2; ++press)
    {
        for (int i = 0; i < 3; ++i)
        {
            board_key_sample(&key, BSP_KEY_HOME, false, now += 20, _record);
        }
        for (int i = 0; i < 2; ++i)
        {
            board_key_sample(&key, BSP_KEY_HOME, true, now += 20, _record);
        }
        assert(s_count == (size_t)press * 3);
        board_key_sample(&key, BSP_KEY_HOME, true, now += 20, _record);
        assert(s_events[s_count - 1] == BSP_KEY_EVENT_DOWN);
        if (press == 0)
        {
            board_key_sample(&key, BSP_KEY_HOME, true, now += 1000, _record);
            board_key_sample(&key, BSP_KEY_HOME, true, now += 20, _record);
            assert(s_count == 2 && s_events[1] == BSP_KEY_EVENT_LONG_PRESS);
        }
        for (int i = 0; i < 3; ++i)
        {
            board_key_sample(&key, BSP_KEY_HOME, false, now += 20, _record);
        }
    }
    assert(s_count == 6 && s_events[2] == BSP_KEY_EVENT_UP);
    assert(s_events[4] == BSP_KEY_EVENT_UP && s_events[5] == BSP_KEY_EVENT_CLICK);
}

int main(void)
{
    cam_fake_reset();
    bool active = true;
    assert(board_input_read_power(&active) == ESP_OK && !active);
    s_power_level = 1;
    assert(board_input_read_power(&active) == ESP_OK && active);
    _test_debounce();
    for (s_failure = BOARD_INIT_STAGE_I2C; s_failure <= BOARD_INIT_STAGE_DISPLAY_PORT; ++s_failure)
    {
        s_audio_calls = 0;
        if (s_failure == BOARD_INIT_STAGE_AUDIO || s_failure == BOARD_INIT_STAGE_POWER)
        {
            assert(bsp_init() == ESP_OK && bsp_hal_get_power() == NULL && bsp_hal_get_audio() == NULL);
            assert(bsp_deinit() == ESP_OK);
        }
        else
        {
            assert(bsp_init() == ESP_ERR_TIMEOUT && bsp_hal_get_screen() == NULL);
            if (s_failure < BOARD_INIT_STAGE_POWER)
            {
                assert(s_audio_calls == 0);
            }
        }
        _assert_empty();
    }
    s_failure = BOARD_INIT_STAGE_CAMERA;
    assert(bsp_init() == ESP_OK);
    assert((bsp_get_capabilities() & BSP_CAPABILITY_CAMERA) == 0U);
    assert(bsp_hal_get_camera() == NULL && !board_camera_is_available());
    assert(bsp_deinit() == ESP_OK);
    _assert_empty();
    s_failure = -1;
    assert(bsp_init() == ESP_OK);
    assert((bsp_get_capabilities() & BSP_CAPABILITY_CAMERA) != 0U &&
           bsp_hal_get_camera() != NULL);
    _test_sd_policy();
    const bsp_screen_ops_t *screen = bsp_hal_get_screen();
    assert(screen != NULL && screen->get_brightness() == UINT8_MAX);
    s_fail_irq = true;
    assert(screen->resume_commit() == ESP_ERR_TIMEOUT);
    assert(!s_scan && s_duty == 0 && screen->is_suspend_committed());
    s_fail_irq = false;
    assert(screen->resume_prepare() == ESP_OK && screen->resume_commit() == ESP_OK);
    uint32_t previous = 0;
    for (unsigned i = 0; i <= UINT8_MAX; ++i)
    {
        assert(screen->set_brightness(i) == ESP_OK && screen->get_brightness() == i);
        assert(i == 0 ? s_duty == 0 : s_duty > previous);
        previous = s_duty;
    }
    assert(previous == 1023 && screen->set_brightness_temp(76) == ESP_OK && s_duty == 305);
    assert(screen->get_brightness() == 255);
    assert(bsp_deinit() == ESP_OK);
    bool *stages[] = {&s_channel, &s_timer, &s_touch, &s_touch_io, &s_panel, &s_panel_io, &s_spi};
    for (unsigned i = 0; i < sizeof(stages) / sizeof(stages[0]); ++i)
    {
        assert(bsp_init() == ESP_OK);
        s_fail_delete = stages[i];
        assert(bsp_deinit() == ESP_FAIL && *stages[i]);
        s_fail_delete = NULL;
        assert(bsp_deinit() == ESP_OK);
        _assert_empty();
    }
    board_camera_test_run();
    _assert_empty();
    puts("P4 initialization, PWM, camera and rollback passed");
    return 0;
}
