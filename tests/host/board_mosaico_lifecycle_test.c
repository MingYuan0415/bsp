#include <assert.h>
#include <string.h>

#include "board_init.h"
#include "board_audio.h"
#include "board_input_common.h"
#include "board_media.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "freertos/task.h"
#include "mosaico_display.h"

static struct
{
    uint16_t version;
    unsigned writes[64];
    unsigned levels[64];
    int modes[64];
    bool held[64];
    bool timer;
    bool channel;
    bool paused;
    bool stopped;
    bool fail_update;
    uint32_t duty;
    unsigned updates;
    bool native;
    bool input;
    bool sensors;
    bool media;
} s_state;

const char *esp_err_to_name(esp_err_t error)
{
    return error == ESP_OK ? "ESP_OK" : "error";
}

esp_err_t esp_efuse_read_field_blob(int field, void *value, size_t bits)
{
    assert(field == ESP_EFUSE_USER_DATA && bits == 16);
    memcpy(value, &s_state.version, sizeof(s_state.version));
    return ESP_OK;
}

void vTaskDelay(TickType_t ticks)
{
    assert(ticks > 0);
}

int gpio_set_level(gpio_num_t pin, unsigned level)
{
    assert(pin == 57 || pin == 60 || (pin == 56 && s_state.version == 0x0100));
    s_state.writes[pin]++;
    s_state.levels[pin] = level;
    return ESP_OK;
}

int gpio_config(const gpio_config_t *config)
{
    for (int pin = 0; pin < 64; ++pin)
    {
        if (config->pin_bit_mask & (1ULL << pin))
        {
            assert(s_state.writes[pin] > 0);
            s_state.modes[pin] = config->mode;
        }
    }
    return ESP_OK;
}

int gpio_hold_en(gpio_num_t pin)
{
    assert(pin == 60 && s_state.stopped);
    s_state.held[pin] = true;
    return ESP_OK;
}

int gpio_hold_dis(gpio_num_t pin)
{
    s_state.held[pin] = false;
    return ESP_OK;
}

esp_err_t ledc_timer_config(const ledc_timer_config_t *timer)
{
    assert(timer->timer_num == LEDC_TIMER_1 && timer->speed_mode == LEDC_LOW_SPEED_MODE);
    assert(timer->freq_hz == 100000 && timer->duty_resolution == LEDC_TIMER_8_BIT);
    assert(timer->deconfigure == s_state.timer);
    assert(!timer->deconfigure || (s_state.paused && !s_state.channel));
    s_state.timer = !timer->deconfigure;
    return ESP_OK;
}

esp_err_t ledc_channel_config(const ledc_channel_config_t *channel)
{
    assert(s_state.timer && channel->gpio_num == 60 && channel->timer_sel == LEDC_TIMER_1);
    assert(channel->channel == LEDC_CHANNEL_1 && channel->duty == 255);
    assert(channel->deconfigure == s_state.channel);
    if (channel->deconfigure)
    {
        assert(s_state.held[60] && s_state.stopped);
    }
    else
    {
        s_state.duty = channel->duty;
    }
    s_state.channel = !channel->deconfigure;
    return ESP_OK;
}

esp_err_t ledc_set_duty(int mode, int channel, uint32_t duty)
{
    assert(s_state.channel && mode == LEDC_LOW_SPEED_MODE && channel == LEDC_CHANNEL_1);
    assert(duty < s_state.duty && !s_state.held[60]);
    s_state.duty = duty;
    return ESP_OK;
}

esp_err_t ledc_update_duty(int mode, int channel)
{
    assert(s_state.channel && mode == LEDC_LOW_SPEED_MODE && channel == LEDC_CHANNEL_1);
    s_state.updates++;
    assert(s_state.duty == 255 - s_state.updates * 255 / 50);
    return s_state.fail_update && s_state.updates == 10 ? ESP_FAIL : ESP_OK;
}

esp_err_t ledc_stop(int mode, int channel, int level)
{
    assert(s_state.channel && mode == LEDC_LOW_SPEED_MODE && channel == LEDC_CHANNEL_1);
    assert(level == (int)s_state.fail_update);
    s_state.stopped = true;
    return ESP_OK;
}

esp_err_t ledc_timer_pause(int mode, int timer)
{
    assert(s_state.timer && mode == LEDC_LOW_SPEED_MODE && timer == LEDC_TIMER_1);
    s_state.paused = true;
    return ESP_OK;
}

esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *config, i2c_master_bus_handle_t *bus)
{
    assert(!s_state.native && !s_state.timer && !s_state.channel);
    assert(!s_state.held[60] && s_state.levels[60] == 0 && s_state.updates == 50);
    assert(config->i2c_port == I2C_NUM_0 && config->flags.enable_internal_pullup);
    bool v10 = s_state.version == 0x0100;
    assert(config->sda_io_num == (v10 ? 0 : 56) && config->scl_io_num == (v10 ? 1 : 3));
    assert(s_state.writes[56] == (unsigned)v10 && s_state.levels[56] == (unsigned)v10);
    s_state.native = true;
    *bus = &s_state.native;
    return ESP_OK;
}

esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t bus)
{
    assert(s_state.native && bus == &s_state.native);
    assert(!s_state.media && !s_state.sensors && !s_state.input);
    mosaico_display_assert_released();
    s_state.native = false;
    return ESP_OK;
}

esp_err_t i2c_master_probe(i2c_master_bus_handle_t bus, uint16_t address, int timeout_ms)
{
    assert(s_state.native && bus == &s_state.native && address == 0x19 && timeout_ms > 0);
    return ESP_FAIL;
}

esp_err_t board_audio_init(void *bus)
{
    (void)bus;
    assert(false);
    return ESP_FAIL;
}

esp_err_t board_audio_deinit(void)
{
    assert(!s_state.media);
    return ESP_OK;
}

esp_err_t board_input_start(void)
{
    assert(BOARD_INPUT_HOME_GPIO == 7 && BOARD_INPUT_PIN_MASK == (1ULL << 7));
    s_state.input = true;
    return ESP_OK;
}

esp_err_t board_input_deinit(void)
{
    assert(s_state.input && !s_state.sensors);
    s_state.input = false;
    return ESP_OK;
}

esp_err_t board_sensors_init(const board_revision_t *rev, i2c_master_bus_handle_t bus,
                             bsp_capabilities_t *capabilities)
{
    assert(s_state.input && s_state.native && bus == &s_state.native);
    assert(rev->hw_version == s_state.version && capabilities != NULL);
    s_state.sensors = true;
    return ESP_OK;
}

esp_err_t board_sensors_deinit(void)
{
    assert(!s_state.media);
    s_state.sensors = false;
    return ESP_OK;
}

esp_err_t board_media_init(void)
{
    assert(s_state.sensors && !s_state.media);
    s_state.media = true;
    return ESP_OK;
}

esp_err_t board_media_deinit(void)
{
    s_state.media = false;
    return ESP_OK;
}

static void _test_init(uint16_t version, bool fail_update, bool fail_touch, esp_err_t expected)
{
    memset(&s_state, 0, sizeof(s_state));
    s_state.version = version;
    s_state.fail_update = fail_update;
    bool v10 = version == 0x0100;
    mosaico_display_expect(&s_state.native, v10 ? 44 : 42, v10 ? 42 : 44, fail_touch);
    assert(bsp_init() == expected);
    if (expected == ESP_OK)
    {
        assert(bsp_is_initialized() && s_state.media);
        assert(bsp_get_capabilities() == (BSP_CAPABILITY_DISPLAY | BSP_CAPABILITY_TOUCH |
                                          BSP_CAPABILITY_INPUT | BSP_CAPABILITY_NAND));
        assert(bsp_hal_get_audio() == NULL);
        bool active = true;
        assert(board_input_read_power(&active) == ESP_OK && !active);
        mosaico_display_test_screen();
    }
    else
    {
        assert(!bsp_is_initialized() && bsp_get_init_state() == BSP_INIT_STATE_FAILED);
        assert(!s_state.native && !s_state.media && !s_state.channel && !s_state.timer);
        mosaico_display_assert_released();
    }
    assert(bsp_deinit() == ESP_OK && bsp_get_capabilities() == BSP_CAPABILITY_NONE);
    assert(!s_state.input && !s_state.native && !s_state.media);
    if (expected == ESP_ERR_NOT_SUPPORTED)
    {
        assert(s_state.updates == 0 && !s_state.stopped);
        assert(!s_state.writes[56] && !s_state.writes[57] && !s_state.writes[60]);
        return;
    }
    assert(s_state.updates == (fail_update ? 10U : 50U));
    assert(s_state.modes[57] == GPIO_MODE_OUTPUT_OD && s_state.levels[57] == 1);
    assert(s_state.modes[60] == GPIO_MODE_OUTPUT && s_state.levels[60] == 1 && !s_state.held[60]);
    assert(s_state.levels[56] == 0);
}

int main(void)
{
    _test_init(0x0101, false, false, ESP_ERR_NOT_SUPPORTED);
    _test_init(0x0100, true, false, ESP_FAIL);
    _test_init(0x0102, false, true, ESP_ERR_TIMEOUT);
    _test_init(0x0100, false, false, ESP_OK);
    _test_init(0x0102, false, false, ESP_OK);
    return 0;
}
