#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

#include "board_init.h"
#include "board_sd_config.h"
#include "board_audio.h"
#include "board_audio_ops.h"
#include "board_camera.h"
#include "board_power.h"
#include "board_sdmmc.h"
#include "bsp_audio.h"
#include "bsp_hal.h"

#define DBG_TAG "board"
#include "mt_log.h"

static board_context_t s_board;

static bool _screen_is_available(void)
{
    return s_board.initialized && s_board.display.port.panel != NULL &&
           s_board.display.port.panel_io != NULL;
}

static esp_err_t _screen_suspend(void)
{
    return board_display_suspend_impl(&s_board);
}

static esp_err_t _screen_resume_prepare(void)
{
    return board_display_resume_prepare_impl(&s_board);
}

static esp_err_t _screen_resume_commit(void)
{
    return board_display_resume_commit_impl(&s_board);
}

static bool _screen_is_suspended(void)
{
    return s_board.display.power_phase != BOARD_DISPLAY_POWER_PHASE_ENABLED ||
           !s_board.display.enabled;
}

static bool _screen_is_suspend_committed(void)
{
    return _board_display_is_suspend_committed(&s_board.display);
}

static esp_err_t _screen_set_brightness(uint8_t brightness)
{
    esp_err_t result = ESP_ERR_INVALID_STATE;
    if (s_board.initialized)
    {
        result = board_display_set_brightness_impl(&s_board, brightness);
        if (result == ESP_OK)
        {
            s_board.settings.brightness = brightness;
        }
    }
    return result;
}

static esp_err_t _screen_set_brightness_temp(uint8_t brightness)
{
    esp_err_t result = ESP_ERR_INVALID_STATE;
    if (s_board.initialized)
    {
        result = board_display_set_brightness_impl(&s_board, brightness);
    }
    return result;
}

static uint8_t _screen_get_brightness(void)
{
    return s_board.settings.brightness;
}

static esp_err_t _screen_set_enabled(bool on)
{
    return board_display_set_enabled_impl(&s_board, on);
}

static esp_err_t _screen_set_power(bool on)
{
    return board_display_set_power_impl(&s_board, on);
}

static const bsp_screen_ops_t s_screen_ops =
{
    .is_available = _screen_is_available,
    .suspend = _screen_suspend,
    .resume_prepare = _screen_resume_prepare,
    .resume_commit = _screen_resume_commit,
    .is_suspended = _screen_is_suspended,
    .is_suspend_committed = _screen_is_suspend_committed,
    .set_brightness = _screen_set_brightness,
    .set_brightness_temp = _screen_set_brightness_temp,
    .get_brightness = _screen_get_brightness,
    .set_enabled = _screen_set_enabled,
    .set_power = _screen_set_power,
};

static esp_err_t _power_poll_irq(uint32_t *status)
{
    if (status == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    board_power_irq_snapshot_t snapshot;
    esp_err_t result = board_power_poll_irq(&snapshot);
    if (result == ESP_OK)
    {
        *status = snapshot.status;
    }
    return result;
}

static const bsp_power_ops_t s_power_ops =
{
    .is_available = board_power_is_available,
    .get_info = board_power_get_info,
    .poll_irq = _power_poll_irq,
    .power_off = board_power_off,
};

static bool _sd_is_available(void)
{
    return true;
}

static esp_err_t _sd_mount(const bsp_sd_config_t *config)
{
    if (config == NULL || !board_sd_path_valid(config->mount_point) ||
            !board_sd_volume_allocation_unit_valid(config->allocation_unit_size))
    {
        return ESP_ERR_INVALID_ARG;
    }
    board_sdmmc_config_t sd_config;
    board_sdmmc_config_init(&sd_config);
    if (config->max_files > 0)
    {
        sd_config.max_files = config->max_files;
    }
    if (s_board.sd_card != NULL)
    {
        if (board_sdmmc_is_mounted(s_board.sd_card))
        {
            const char *path = board_sdmmc_get_mount_path(s_board.sd_card);
            return strcmp(config->mount_point, path) == 0 &&
                   sd_config.max_files == s_board.sd_max_files &&
                   config->allocation_unit_size == s_board.sd_allocation_unit ?
                   ESP_OK : ESP_ERR_INVALID_STATE;
        }
        esp_err_t result = board_sdmmc_unmount(s_board.sd_card);
        if (result != ESP_OK)
        {
            return result;
        }
        s_board.sd_card = NULL;
    }

    memcpy(sd_config.mount_path, config->mount_point, strlen(config->mount_point) + 1U);
    sd_config.format_if_mount_failed = config->format_if_mount_failed;
    sd_config.allocation_unit_size = config->allocation_unit_size;
    const esp_err_t result = board_sdmmc_mount(&sd_config, &s_board.sd_card);
    if (result == ESP_OK)
    {
        s_board.sd_max_files = sd_config.max_files;
        s_board.sd_allocation_unit = sd_config.allocation_unit_size;
    }
    return result;
}

static esp_err_t _sd_unmount(void)
{
    if (s_board.sd_card == NULL)
    {
        return ESP_OK;
    }
    esp_err_t result = board_sdmmc_unmount(s_board.sd_card);
    if (result == ESP_OK)
    {
        s_board.sd_card = NULL;
    }
    return result;
}

static bool _sd_is_mounted(void)
{
    return board_sdmmc_is_mounted(s_board.sd_card);
}

static const char *_sd_get_mount_point(void)
{
    return board_sdmmc_get_mount_path(s_board.sd_card);
}

static esp_err_t _sd_format(const bsp_sd_config_t *config)
{
    if (!_sd_is_mounted())
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (config == NULL || !board_sd_path_valid(config->mount_point) ||
            strcmp(config->mount_point, _sd_get_mount_point()) != 0)
    {
        return ESP_ERR_INVALID_ARG;
    }
    return board_sdmmc_format(s_board.sd_card);
}

static esp_err_t _sd_get_space(uint64_t *total_bytes, uint64_t *free_bytes)
{
    return board_sdmmc_get_space(s_board.sd_card, total_bytes, free_bytes);
}

static const bsp_sd_ops_t s_sd_ops =
{
    .is_available = _sd_is_available,
    .mount = _sd_mount,
    .unmount = _sd_unmount,
    .is_mounted = _sd_is_mounted,
    .get_mount_point = _sd_get_mount_point,
    .format = _sd_format,
    .get_space = _sd_get_space,
};

__attribute__((weak)) esp_err_t board_init_stage_gate(board_init_stage_t stage)
{
    (void)stage;
    return ESP_OK;
}

static esp_err_t _board_i2c_init(board_context_t *board)
{
    if (board->i2c_bus != NULL)
    {
        return ESP_OK;
    }
    const i2c_master_bus_config_t bus_config =
    {
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .i2c_port = BOARD_I2C_PORT,
        .scl_io_num = BOARD_I2C_PIN_SCL,
        .sda_io_num = BOARD_I2C_PIN_SDA,
        .glitch_ignore_cnt = 7,
        .flags = {
            .enable_internal_pullup = false,
        },
    };
    return i2c_new_master_bus(&bus_config, &board->i2c_bus);
}

static bool _board_camera_resources_held(void)
{
#if defined(MT_BOARD_HAS_CAMERA)
    return board_camera_has_resources();
#else
    return false;
#endif
}

static bool _board_has_resources(void)
{
    return s_board.i2c_bus != NULL ||
           s_board.camera_initialized ||
           _board_camera_resources_held() ||
           board_power_has_resources() ||
           s_board.audio_initialized ||
           s_board.sd_card != NULL ||
           s_board.display.port.panel != NULL ||
           s_board.display.port.panel_io != NULL ||
           s_board.display.port.touch != NULL ||
           s_board.display.port.touch_io != NULL ||
           s_board.display.backlight_timer ||
           s_board.display.spi_bus_initialized;
}

static esp_err_t _board_register_interfaces(void)
{
    esp_err_t result = board_init_stage_gate(BOARD_INIT_STAGE_SCREEN_OPS);
    if (result == ESP_OK)
    {
        result = bsp_hal_register_screen(&s_screen_ops);
    }
    if (result != ESP_OK)
    {
        return result;
    }

    if ((s_board.capabilities & BSP_CAPABILITY_POWER) != 0U)
    {
        result = bsp_hal_register_power(&s_power_ops);
        if (result != ESP_OK)
        {
            return result;
        }
    }

    if ((s_board.capabilities & BSP_CAPABILITY_AUDIO) != 0U)
    {
        result = bsp_hal_register_audio(&s_audio_ops);
        if (result != ESP_OK)
        {
            return result;
        }
    }
    if ((s_board.capabilities & BSP_CAPABILITY_SD) != 0U)
    {
        result = bsp_hal_register_sd(&s_sd_ops);
        if (result != ESP_OK)
        {
            return result;
        }
    }
#if defined(MT_BOARD_HAS_CAMERA)
    if ((s_board.capabilities & BSP_CAPABILITY_CAMERA) != 0U)
    {
        result = bsp_hal_register_camera(board_camera_get_ops());
        if (result != ESP_OK)
        {
            return result;
        }
    }
#endif

    const bsp_display_port_t port = s_board.display.port;
    result = board_init_stage_gate(BOARD_INIT_STAGE_DISPLAY_PORT);
    if (result == ESP_OK)
    {
        result = bsp_display_set_port(&port);
    }
    return result;
}

static esp_err_t _board_optional_devices_init(void)
{
    esp_err_t result = board_init_stage_gate(BOARD_INIT_STAGE_POWER);
    if (result == ESP_OK)
    {
        result = board_power_init(s_board.i2c_bus);
    }
    if (result == ESP_OK)
    {
        s_board.capabilities |= BSP_CAPABILITY_POWER;
    }
    else
    {
        LOG_W("power init failed: %s", esp_err_to_name(result));
        result = board_power_deinit();
        if (result != ESP_OK)
        {
            return result;
        }
    }
    result = board_init_stage_gate(BOARD_INIT_STAGE_AUDIO);
    if (result == ESP_OK)
    {
        result = board_audio_init(s_board.i2c_bus);
    }
    if (result == ESP_OK)
    {
        s_board.audio_initialized = true;
        s_board.capabilities |= BSP_CAPABILITY_AUDIO;
    }
    else
    {
        LOG_W("audio init failed: %s", esp_err_to_name(result));
        result = board_audio_deinit();
        s_board.audio_initialized = result != ESP_OK;
    }
#if defined(MT_BOARD_HAS_CAMERA)
    /* Optional OV5647 probe: never auto-start streaming and never block BSP. */
    esp_err_t camera_result =
        board_init_stage_gate(BOARD_INIT_STAGE_CAMERA);
    if (camera_result == ESP_OK)
    {
        camera_result = board_camera_init(s_board.i2c_bus);
    }
    if (camera_result == ESP_OK)
    {
        s_board.camera_initialized = true;
        s_board.capabilities |= BSP_CAPABILITY_CAMERA;
    }
    else
    {
        LOG_W("camera init failed: %s", esp_err_to_name(camera_result));
        const esp_err_t cleanup_result = board_camera_deinit();
        if (cleanup_result != ESP_OK)
        {
            LOG_W("camera rollback incomplete: %s",
                  esp_err_to_name(cleanup_result));
        }
        s_board.camera_initialized = false;
        if (result == ESP_OK && cleanup_result != ESP_OK &&
                _board_camera_resources_held())
        {
            result = cleanup_result;
        }
    }
#endif
    return result;
}

esp_err_t board_init(void)
{
    if (s_board.initialized)
    {
        return ESP_OK;
    }
    if (_board_has_resources())
    {
        const esp_err_t result = board_deinit();
        if (result != ESP_OK)
        {
            return result;
        }
    }

    LOG_I("board init start");
    s_board.capabilities = BSP_CAPABILITY_NONE;
    s_board.settings.brightness = UINT8_MAX;

    esp_err_t result = board_init_stage_gate(BOARD_INIT_STAGE_I2C);
    if (result == ESP_OK)
    {
        result = _board_i2c_init(&s_board);
    }
    if (result == ESP_OK)
    {
        result = board_init_stage_gate(BOARD_INIT_STAGE_INPUT);
    }
    if (result == ESP_OK)
    {
        result = board_input_init();
    }
    if (result == ESP_OK)
    {
        s_board.capabilities |= BSP_CAPABILITY_INPUT;
        result = board_init_stage_gate(BOARD_INIT_STAGE_DISPLAY);
    }
    if (result == ESP_OK)
    {
        result = board_display_init(&s_board);
    }
    if (result == ESP_OK)
    {
        s_board.capabilities |= BSP_CAPABILITY_DISPLAY | BSP_CAPABILITY_TOUCH;
        result = _board_optional_devices_init();
    }
#if defined(MT_BOARD_HAS_SD)
    /* The SD slot is always wired on this board; the card itself is mounted
     * on demand by the storage service. */
    s_board.capabilities |= BSP_CAPABILITY_SD;
#endif
    if (result == ESP_OK)
    {
        result = _board_register_interfaces();
    }
    if (result != ESP_OK)
    {
        const esp_err_t cleanup_result = board_deinit();
        if (cleanup_result != ESP_OK)
        {
            LOG_E("board init rollback failed: %s",
                  esp_err_to_name(cleanup_result));
        }
        return result;
    }

    s_board.initialized = true;
    LOG_I("board init done - screen %dx%d", BOARD_LCD_HOR_RES,
          BOARD_LCD_VER_RES);
    return ESP_OK;
}

esp_err_t board_deinit(void)
{
    s_board.initialized = false;
    s_board.capabilities = BSP_CAPABILITY_NONE;

    esp_err_t first_error = ESP_OK;
    esp_err_t result = board_input_deinit();
    if (result != ESP_OK)
    {
        /* The input task can still invoke the app callback. Keep the display,
         * audio, power and I2C resources alive until the handshake succeeds. */
        return result;
    }
#if defined(MT_BOARD_HAS_CAMERA)
    /* Release the camera (and stop its users of shared I2C0) before the bus. */
    result = board_camera_deinit();
    if (first_error == ESP_OK && result != ESP_OK)
    {
        first_error = result;
    }
    s_board.camera_initialized = false;
#endif
    result = board_display_deinit(&s_board);
    if (first_error == ESP_OK && result != ESP_OK)
    {
        first_error = result;
    }
    if (s_board.audio_initialized)
    {
        result = board_audio_deinit();
        if (first_error == ESP_OK && result != ESP_OK)
        {
            first_error = result;
        }
        if (result == ESP_OK)
        {
            s_board.audio_initialized = false;
        }
    }
    if (s_board.sd_card != NULL)
    {
        result = _sd_unmount();
        if (first_error == ESP_OK && result != ESP_OK)
        {
            first_error = result;
        }
    }
    result = board_power_deinit();
    if (first_error == ESP_OK && result != ESP_OK)
    {
        first_error = result;
    }
    if (s_board.i2c_bus != NULL && !board_power_has_resources() &&
            !_board_camera_resources_held() &&
            !s_board.audio_initialized && s_board.display.port.touch_io == NULL)
    {
        result = i2c_del_master_bus(s_board.i2c_bus);
        if (first_error == ESP_OK && result != ESP_OK)
        {
            first_error = result;
        }
        if (result == ESP_OK)
        {
            s_board.i2c_bus = NULL;
        }
    }
    return first_error;
}

bsp_capabilities_t board_get_capabilities(void)
{
    return s_board.capabilities;
}

bsp_wakeup_descriptor_t board_get_wakeup_descriptor(void)
{
    const bsp_wakeup_descriptor_t descriptor = {0};
    return descriptor;
}

i2c_master_bus_handle_t board_get_i2c_bus(void)
{
    return s_board.i2c_bus;
}
