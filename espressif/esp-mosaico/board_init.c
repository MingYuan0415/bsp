#define DBG_TAG "mosaico"
#include "mt_log.h"

#include "board_init.h"
#ifdef ESP_PLATFORM
    #include "esp_system.h"
#endif
#include "board_media.h"
#include "board_camera.h"
#include "board_audio.h"
#include "board_audio_ops.h"
#include "board_input_common.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/cache_ll.h"


static const board_revision_t *s_revision;
static i2c_master_bus_handle_t s_bus;
static bsp_capabilities_t s_caps;
static bool s_input;

/* These flags track the temporary resources that still need releasing if a
 * handoff fails. Board initialization and teardown run serially. */
static bool s_rail_timer;
static bool s_rail_channel;
static const ledc_timer_config_t s_timer_cfg =
{
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .timer_num = LEDC_TIMER_1,
    .duty_resolution = LEDC_TIMER_8_BIT,
    .freq_hz = 100000,
    .clk_cfg = LEDC_AUTO_CLK,
};
static const ledc_channel_config_t s_channel_cfg =
{
    .gpio_num = BOARD_RAIL_GPIO,
    .channel = LEDC_CHANNEL_1,
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .timer_sel = LEDC_TIMER_1,
    .duty = 255U,
};

static esp_err_t _board_output(gpio_num_t pin, gpio_mode_t mode, int level)
{
    esp_err_t result = gpio_set_level(pin, level);
    if (result == ESP_OK)
    {
        const gpio_config_t cfg =
        {
            .pin_bit_mask = 1ULL << pin,
            .mode = mode,
        };
        result = gpio_config(&cfg);
    }
    if (result == ESP_OK)
    {
        result = gpio_hold_dis(pin);
    }
    if (result == ESP_OK)
    {
        /* Keep board power outputs driven in light sleep. R51 pulls the
         * active-low VCC switch off if GPIO60 is left floating. */
        result = gpio_sleep_sel_dis(pin);
    }
    return result;
}

static esp_err_t _board_finish_rail(int level)
{
    esp_err_t result = ESP_OK;
    if (s_rail_channel)
    {
        ledc_channel_config_t channel = s_channel_cfg;
        result = ledc_stop(channel.speed_mode, channel.channel, level);
        if (result == ESP_OK)
        {
            result = gpio_hold_en(BOARD_RAIL_GPIO);
        }
        if (result == ESP_OK)
        {
            /* Removing the channel disables GPIO output. Keep the previous
             * level held until the pin is configured for ordinary output. */
            channel.deconfigure = true;
            result = ledc_channel_config(&channel);
            s_rail_channel = result != ESP_OK;
        }
    }
    if (result == ESP_OK)
    {
        result = _board_output(BOARD_RAIL_GPIO, GPIO_MODE_OUTPUT, level);
    }
    if (result == ESP_OK && s_rail_timer)
    {
        ledc_timer_config_t timer = s_timer_cfg;
        result = ledc_timer_pause(timer.speed_mode, timer.timer_num);
        if (result == ESP_OK)
        {
            timer.deconfigure = true;
            result = ledc_timer_config(&timer);
            s_rail_timer = result != ESP_OK;
        }
    }
    return result;
}

/* The display and expansion rails share an active-low high-side switch.
 * Match the board's 50 ms soft start to limit battery inrush. */
static esp_err_t _board_enable_rail(void)
{
    esp_err_t result = ledc_timer_config(&s_timer_cfg);
    if (result != ESP_OK)
    {
        return result;
    }
    s_rail_timer = true;
    result = ledc_channel_config(&s_channel_cfg);
    if (result != ESP_OK)
    {
        return result;
    }
    s_rail_channel = true;
    result = gpio_hold_dis(BOARD_RAIL_GPIO);
    for (uint32_t step = 1; result == ESP_OK && step <= 50U; ++step)
    {
        result = ledc_set_duty(s_channel_cfg.speed_mode, s_channel_cfg.channel,
                               255U - step * 255U / 50U);
        if (result == ESP_OK)
        {
            result = ledc_update_duty(s_channel_cfg.speed_mode, s_channel_cfg.channel);
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    return result == ESP_OK ? _board_finish_rail(0) : result;
}

/* SAM8108 handles POWER independently. BOOT supplies the logical power key. */
esp_err_t board_input_read_power(bool *active)
{
    *active = gpio_get_level(BOARD_POWER_KEY_GPIO) == 0;
    return ESP_OK;
}

bsp_capabilities_t board_get_capabilities(void)
{
    return s_caps;
}

bsp_wakeup_descriptor_t board_get_wakeup_descriptor(void)
{
    const uint64_t wrist = (s_caps & BSP_CAPABILITY_IMU) ? 1ULL << BOARD_SENSOR_INT : 0;
    return (bsp_wakeup_descriptor_t)
    {
        .gpio_mask = BOARD_INPUT_PIN_MASK | wrist,
        .active_low_mask = BOARD_INPUT_PIN_MASK | wrist,
        .wrist_mask = wrist,
        .digital_mask = 1ULL << BOARD_POWER_KEY_GPIO,
    };
}

esp_err_t board_init(void)
{
    if (s_revision != NULL)
    {
        esp_err_t cleanup = board_deinit();
        if (cleanup != ESP_OK)
        {
            return cleanup;
        }
    }
    uint16_t version = 0;
    esp_err_t result = esp_efuse_read_field_blob(ESP_EFUSE_USER_DATA, &version, 16);
    if (result != ESP_OK)
    {
        return result;
    }
    s_revision = board_revision_lookup(version);
    if (s_revision == NULL)
    {
        LOG_E("unknown hardware revision 0x%04x, GPIO setup skipped", version);
        return ESP_ERR_NOT_SUPPORTED;
    }
    /* S31 shares L1 D-cache between the cores. Under sustained display traffic
     * the IDF 6.1 random arbiter can starve CPU0 until its DBUS times out.
     * Use round-robin arbitration and release the bus after each request.
     * This is a board-wide policy, independent of display sleep and teardown. */
    cache_ll_preload_set_strategy(CACHE_LL_LEVEL_EXT_MEM, CACHE_TYPE_DATA,
                                  CACHE_LL_ID_ALL, CACHE_LL_PRELOAD_AFTER_FETCH);
    LOG_I("CoreBoard v%u.%u I2C=%d/%d LCD CLK/RST=%d/%d",
          version >> 8, version & 255U, s_revision->i2c_sda, s_revision->i2c_scl,
          s_revision->lcd_clk, s_revision->lcd_rst);
    result = _board_output(BOARD_SHUTDOWN_GPIO, GPIO_MODE_OUTPUT_OD, 1);
    if (result == ESP_OK)
    {
#ifdef ESP_PLATFORM
        if (esp_reset_reason() == ESP_RST_DEEPSLEEP)
        {
            /* GPIO60 was held low. Keep the IMU's latched status intact. */
            result = _board_output(BOARD_RAIL_GPIO, GPIO_MODE_OUTPUT, 0);
        }
        else
#endif
        {
            result = _board_enable_rail();
        }
    }
    if (result == ESP_OK && s_revision->codec_power >= 0)
    {
        result = _board_output(s_revision->codec_power, GPIO_MODE_OUTPUT, 1);
    }
    if (result != ESP_OK)
    {
        return result;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    const i2c_master_bus_config_t cfg =
    {
        .i2c_port = I2C_NUM_0,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .sda_io_num = s_revision->i2c_sda,
        .scl_io_num = s_revision->i2c_scl,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    result = i2c_new_master_bus(&cfg, &s_bus);
    if (result != ESP_OK)
    {
        return result;
    }
#ifdef ESP_PLATFORM
    if (esp_reset_reason() == ESP_RST_DEEPSLEEP)
    {
        board_sleep_wake(s_bus);
    }
#endif
    result = board_display_init(s_revision, s_bus);
    if (result != ESP_OK)
    {
        LOG_E("display init: %s", esp_err_to_name(result));
        return result;
    }
    s_caps = BSP_CAPABILITY_DISPLAY | BSP_CAPABILITY_TOUCH;
    /* An EXT1 pad hold can survive a software reset during sleep recovery. */
    gpio_hold_dis(BOARD_INPUT_HOME_GPIO);
    gpio_hold_dis(BOARD_SENSOR_INT);
    result = board_input_start();
    if (result != ESP_OK)
    {
        return result;
    }
    s_input = true;
    s_caps |= BSP_CAPABILITY_INPUT;
    result = board_sensors_init(s_revision, s_bus, &s_caps);
    if (result != ESP_OK)
    {
        return result;
    }
    if (i2c_master_probe(s_bus, 0x19, 50) == ESP_OK && board_audio_init(s_bus) == ESP_OK)
    {
        result = bsp_hal_register_audio(&s_audio_ops);
        if (result != ESP_OK)
        {
            return result;
        }
        s_caps |= BSP_CAPABILITY_AUDIO;
    }
    else
    {
        LOG_W("ES8311 unavailable");
    }
    result = board_media_init();
    if (result == ESP_OK)
    {
        s_caps |= BSP_CAPABILITY_NAND;
        result = board_camera_init(s_revision, s_bus, &s_caps);
    }
    return result;
}

esp_err_t board_deinit(void)
{
    if (s_revision == NULL)
    {
        return ESP_OK;
    }
    esp_err_t result = board_camera_deinit();
    if (result == ESP_OK)
    {
        result = board_media_deinit();
    }
    if (result == ESP_OK)
    {
        result = board_audio_deinit();
    }
    if (result == ESP_OK)
    {
        result = board_sensors_deinit();
    }
    if (result == ESP_OK && s_input)
    {
        result = board_input_deinit();
        s_input = result != ESP_OK;
    }
    if (result == ESP_OK)
    {
        result = board_display_deinit();
    }
    if (result == ESP_OK && s_bus != NULL)
    {
        result = i2c_del_master_bus(s_bus);
        if (result == ESP_OK)
        {
            s_bus = NULL;
        }
    }
    if (result == ESP_OK)
    {
        const esp_err_t codec = s_revision->codec_power >= 0 ?
                                gpio_set_level(s_revision->codec_power, 0) : ESP_OK;
        const esp_err_t rail = _board_finish_rail(1);
        if (codec != ESP_OK || rail != ESP_OK)
        {
            return codec != ESP_OK ? codec : rail;
        }
        s_revision = NULL;
        s_caps = BSP_CAPABILITY_NONE;
    }
    return result;
}
