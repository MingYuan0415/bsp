#include <assert.h>
#include <string.h>

#include "board_init.h"
#include "board_audio.h"
#include "board_input_common.h"
#include "board_media.h"
#include "board_camera.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "freertos/task.h"
#include "hal/cache_ll.h"
#include "mosaico_display.h"

static struct
{
    uint16_t version;
    bool cache_configured;
    unsigned writes[64];
    unsigned levels[64];
    int modes[64];
    bool held[64];
    bool retained[64];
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
    bool camera_present;
    bool camera_fail;
    bool camera;
    unsigned camera_inits;
    unsigned camera_deinits;
    int fault;
    bool faulted;
} s_state;

enum
{
    FAULT_NONE,
    FAULT_LEDC_STOP,
    FAULT_HOLD_EN,
    FAULT_CHANNEL_DEINIT,
    FAULT_TIMER_PAUSE,
    FAULT_TIMER_DEINIT,
    FAULT_GPIO60_HIGH,
    FAULT_GPIO56_LOW,
    FAULT_SLEEP_SEL_RESET,
};

static bool _fault_once(int fault)
{
    if (s_state.fault == fault && !s_state.faulted)
    {
        s_state.faulted = true;
        return true;
    }
    return false;
}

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

void cache_ll_preload_set_strategy(uint32_t level, cache_type_t type,
                                   uint32_t id, cache_ll_preload_strategy_t strategy)
{
    assert(level == CACHE_LL_LEVEL_EXT_MEM && type == CACHE_TYPE_DATA);
    assert(id == CACHE_LL_ID_ALL && strategy == CACHE_LL_PRELOAD_AFTER_FETCH);
    assert(!s_state.native);
    s_state.cache_configured = true;
}

int gpio_get_level(gpio_num_t pin)
{
    assert(pin == 61);
    return s_state.levels[pin];
}

int gpio_set_level(gpio_num_t pin, unsigned level)
{
    assert(pin == 57 || pin == 60 || (pin == 56 && s_state.version == 0x0100));
    if ((pin == 60 && level == 1 && _fault_once(FAULT_GPIO60_HIGH)) ||
            (pin == 56 && level == 0 && _fault_once(FAULT_GPIO56_LOW)))
    {
        return ESP_FAIL;
    }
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
            if (pin == GPIO_NUM_43)
            {
                assert(config->mode == GPIO_MODE_INPUT &&
                       config->intr_type == GPIO_INTR_NEGEDGE);
            }
            else
            {
                assert(s_state.writes[pin] > 0);
            }
            s_state.modes[pin] = config->mode;
        }
    }
    return ESP_OK;
}

int gpio_hold_en(gpio_num_t pin)
{
    assert(pin == 60 && s_state.stopped);
    if (_fault_once(FAULT_HOLD_EN))
    {
        return ESP_FAIL;
    }
    s_state.held[pin] = true;
    return ESP_OK;
}

int gpio_hold_dis(gpio_num_t pin)
{
    s_state.held[pin] = false;
    return ESP_OK;
}

int gpio_sleep_sel_dis(gpio_num_t pin)
{
    assert(pin >= 0 && pin < 64);
    int reset = s_state.version == 0x0100 ? 42 : 44;
    if (pin == reset && _fault_once(FAULT_SLEEP_SEL_RESET))
    {
        return ESP_FAIL;
    }
    s_state.retained[pin] = true;
    return ESP_OK;
}

esp_err_t ledc_timer_config(const ledc_timer_config_t *timer)
{
    assert(timer->timer_num == LEDC_TIMER_1 && timer->speed_mode == LEDC_LOW_SPEED_MODE);
    assert(timer->freq_hz == 100000 && timer->duty_resolution == LEDC_TIMER_8_BIT);
    assert(timer->deconfigure == s_state.timer);
    assert(!timer->deconfigure || (s_state.paused && !s_state.channel));
    if (timer->deconfigure && _fault_once(FAULT_TIMER_DEINIT))
    {
        return ESP_FAIL;
    }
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
        if (_fault_once(FAULT_CHANNEL_DEINIT))
        {
            return ESP_FAIL;
        }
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
    assert(level == (int)(s_state.fail_update || s_state.faulted));
    if (_fault_once(FAULT_LEDC_STOP))
    {
        return ESP_FAIL;
    }
    s_state.stopped = true;
    return ESP_OK;
}

esp_err_t ledc_timer_pause(int mode, int timer)
{
    assert(s_state.timer && mode == LEDC_LOW_SPEED_MODE && timer == LEDC_TIMER_1);
    if (_fault_once(FAULT_TIMER_PAUSE))
    {
        return ESP_FAIL;
    }
    s_state.paused = true;
    return ESP_OK;
}

esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *config, i2c_master_bus_handle_t *bus)
{
    assert(s_state.cache_configured);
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
    assert(!s_state.media && !s_state.sensors && !s_state.input && !s_state.camera);
    assert(s_state.camera_deinits == s_state.camera_inits);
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
    assert(BOARD_INPUT_HOME_GPIO == 7 && BOARD_POWER_KEY_GPIO == 61);
    assert(BOARD_INPUT_PIN_MASK == ((1ULL << 7) | (1ULL << 61)));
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
    assert(s_state.camera_deinits == s_state.camera_inits && !s_state.camera);
    s_state.media = false;
    return ESP_OK;
}

esp_err_t board_camera_init(const board_revision_t *rev, i2c_master_bus_handle_t bus,
                            bsp_capabilities_t *capabilities)
{
    assert(s_state.media && s_state.native && bus == &s_state.native);
    assert(rev->hw_version == s_state.version && capabilities != NULL);
    assert(s_state.camera_inits == 0);
    s_state.camera_inits++;
    s_state.camera = true;
    if (s_state.camera_fail)
    {
        return ESP_FAIL;
    }
    if (s_state.camera_present)
    {
        *capabilities |= BSP_CAPABILITY_CAMERA;
    }
    return ESP_OK;
}

esp_err_t board_camera_deinit(void)
{
    if (!s_state.camera)
    {
        return ESP_OK;
    }
    assert(s_state.native && s_state.media);
    s_state.camera_deinits++;
    s_state.camera = false;
    return ESP_OK;
}

typedef enum
{
    TEST_SCENARIO_NORMAL,
    TEST_SCENARIO_FAIL_RAIL,
    TEST_SCENARIO_FAIL_TOUCH,
    TEST_SCENARIO_CAMERA_PRESENT,
    TEST_SCENARIO_CAMERA_FAIL,
} test_scenario_t;

static void _test_init(uint16_t version, test_scenario_t scenario, esp_err_t expected)
{
    memset(&s_state, 0, sizeof(s_state));
    s_state.version = version;
    s_state.fail_update = scenario == TEST_SCENARIO_FAIL_RAIL;
    bool fail_touch = scenario == TEST_SCENARIO_FAIL_TOUCH;
    bool camera_present = scenario == TEST_SCENARIO_CAMERA_PRESENT ||
                          scenario == TEST_SCENARIO_CAMERA_FAIL;
    s_state.camera_present = camera_present;
    s_state.camera_fail = scenario == TEST_SCENARIO_CAMERA_FAIL;
    bool v10 = version == 0x0100;
    mosaico_display_expect(&s_state.native, v10 ? 44 : 42, v10 ? 42 : 44, fail_touch);
    assert(bsp_init() == expected);
    assert(s_state.cache_configured == (expected != ESP_ERR_NOT_SUPPORTED));
    if (expected == ESP_OK)
    {
        assert(s_state.retained[60] && s_state.retained[50]);
        assert(s_state.retained[v10 ? 42 : 44]);
        assert(!s_state.retained[v10 ? 44 : 42]);
        assert(bsp_is_initialized() && s_state.media);
        assert(bsp_get_capabilities() == (BSP_CAPABILITY_DISPLAY | BSP_CAPABILITY_TOUCH |
                                          BSP_CAPABILITY_INPUT | BSP_CAPABILITY_NAND |
                                          (camera_present ? BSP_CAPABILITY_CAMERA : 0)));
        assert(bsp_hal_get_audio() == NULL);
        bsp_wakeup_descriptor_t wake = {0};
        assert(bsp_get_wakeup_descriptor(&wake) == ESP_OK);
        assert(wake.gpio_mask == BOARD_INPUT_PIN_MASK && wake.active_low_mask == wake.gpio_mask);
        assert(wake.digital_mask == (1ULL << 61) && !wake.wrist_mask);
        bool active = false;
        assert(board_input_read_power(&active) == ESP_OK && active);
        s_state.levels[61] = 1;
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
    assert(!s_state.input && !s_state.native && !s_state.media && !s_state.camera);
    unsigned want_camera_inits = (!s_state.fail_update && !fail_touch &&
                                  expected != ESP_ERR_NOT_SUPPORTED) ? 1 : 0;
    assert(s_state.camera_inits == want_camera_inits && s_state.camera_deinits == want_camera_inits);
    if (expected == ESP_ERR_NOT_SUPPORTED)
    {
        assert(s_state.updates == 0 && !s_state.stopped);
        assert(!s_state.writes[56] && !s_state.writes[57] && !s_state.writes[60]);
        return;
    }
    assert(s_state.updates == (s_state.fail_update ? 10U : 50U));
    assert(s_state.modes[57] == GPIO_MODE_OUTPUT_OD && s_state.levels[57] == 1);
    assert(s_state.modes[60] == GPIO_MODE_OUTPUT && s_state.levels[60] == 1 && !s_state.held[60]);
    assert(s_state.levels[56] == 0);
}

static void _test_fault(uint16_t version, int fault)
{
    bool soft_start = fault != FAULT_GPIO60_HIGH && fault != FAULT_GPIO56_LOW;
    memset(&s_state, 0, sizeof(s_state));
    s_state.version = version;
    s_state.fault = fault;
    mosaico_display_expect(&s_state.native, version == 0x0100 ? 44 : 42,
                           version == 0x0100 ? 42 : 44, false);
    if (soft_start)
    {
        assert(bsp_init() == ESP_FAIL && s_state.faulted);
        assert(!bsp_is_initialized() && !s_state.native);
        assert(!s_state.channel && !s_state.timer && !s_state.held[60]);
        assert(s_state.levels[60] == 1);
        mosaico_display_assert_released();
        assert(bsp_deinit() == ESP_OK);
        if (fault == FAULT_SLEEP_SEL_RESET)
        {
            _test_init(version, TEST_SCENARIO_NORMAL, ESP_OK);
        }
    }
    else
    {
        assert(bsp_init() == ESP_OK);
        assert(bsp_deinit() == ESP_FAIL && s_state.faulted);
        assert(bsp_deinit() == ESP_OK);
        assert(bsp_get_capabilities() == BSP_CAPABILITY_NONE);
        assert(!s_state.native && !s_state.channel && !s_state.timer && !s_state.held[60]);
        assert(s_state.levels[60] == 1);
        if (version == 0x0100)
        {
            assert(s_state.levels[56] == 0);
        }
    }
}

int main(void)
{
    assert(strcmp(bsp_hal_get_camera_left_connector(), "H2") == 0);
    for (int fault = FAULT_LEDC_STOP; fault <= FAULT_TIMER_DEINIT; ++fault)
    {
        _test_fault(0x0100, fault);
        _test_fault(0x0102, fault);
    }
    _test_fault(0x0100, FAULT_GPIO60_HIGH);
    _test_fault(0x0102, FAULT_GPIO60_HIGH);
    _test_fault(0x0100, FAULT_GPIO56_LOW);
    _test_fault(0x0100, FAULT_SLEEP_SEL_RESET);
    _test_fault(0x0102, FAULT_SLEEP_SEL_RESET);
    _test_init(0x0101, TEST_SCENARIO_NORMAL, ESP_ERR_NOT_SUPPORTED);
    _test_init(0x0100, TEST_SCENARIO_FAIL_RAIL, ESP_FAIL);
    _test_init(0x0102, TEST_SCENARIO_FAIL_TOUCH, ESP_ERR_TIMEOUT);
    _test_init(0x0100, TEST_SCENARIO_NORMAL, ESP_OK);
    _test_init(0x0102, TEST_SCENARIO_NORMAL, ESP_OK);
    _test_init(0x0100, TEST_SCENARIO_CAMERA_PRESENT, ESP_OK);
    _test_init(0x0102, TEST_SCENARIO_CAMERA_PRESENT, ESP_OK);
    _test_init(0x0102, TEST_SCENARIO_CAMERA_FAIL, ESP_FAIL);
    return 0;
}
