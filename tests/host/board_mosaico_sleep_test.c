#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "bsp_mosaico_sleep.h"
#include "board_init.h"
#include "bmi270_api.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/rtc_io.h"
#include "esp_sleep.h"
#include "ulp_lp_core.h"

#define PIN_BIT(pin) (UINT64_C(1) << (pin))
#define MASK_HOME PIN_BIT(BOARD_INPUT_HOME_GPIO)
#define MASK_WRIST PIN_BIT(BOARD_SENSOR_INT)
#define HOLDS_MASK (PIN_BIT(BOARD_RAIL_GPIO) | PIN_BIT(BOARD_SHUTDOWN_GPIO))

__asm__(
    ".pushsection .rodata\n"
    ".global _binary_mosaico_wrist_bin_start\n"
    "_binary_mosaico_wrist_bin_start:\n"
    ".byte 0x5a\n"
    ".global _binary_mosaico_wrist_bin_end\n"
    "_binary_mosaico_wrist_bin_end:\n"
    ".popsection\n");

static struct
{
    int sensor_level;
    int rtc_level;
    uint64_t holds;
    bool loaded;
    bool running;
    bool rtc_inited;
    bool rtc_wakeup;
    bool ulp_armed;
    bool wakeup_cleared;
    esp_err_t fail_load;
    esp_err_t fail_run;
    esp_err_t fail_enable;
    uint32_t causes;
    bool read_status;
} state;

static void _reset_state(void)
{
    memset(&state, 0, sizeof(state));
    state.sensor_level = 1;
    state.rtc_level = 1;
}

int gpio_get_level(gpio_num_t pin)
{
    assert(pin == BOARD_SENSOR_INT && !state.rtc_inited);
    return state.sensor_level;
}

int gpio_hold_en(gpio_num_t pin)
{
    state.holds |= PIN_BIT(pin);
    return ESP_OK;
}

int gpio_hold_dis(gpio_num_t pin)
{
    state.holds &= ~PIN_BIT(pin);
    return ESP_OK;
}

esp_err_t rtc_gpio_init(gpio_num_t pin)
{
    assert(pin == BOARD_SENSOR_INT);
    state.rtc_inited = true;
    return ESP_OK;
}

esp_err_t rtc_gpio_deinit(gpio_num_t pin)
{
    if (pin == BOARD_SENSOR_INT)
    {
        state.rtc_inited = false;
    }
    return ESP_OK;
}

esp_err_t rtc_gpio_set_direction(gpio_num_t pin, rtc_gpio_mode_t mode)
{
    assert(pin == BOARD_SENSOR_INT && mode == RTC_GPIO_MODE_INPUT_ONLY);
    return ESP_OK;
}

esp_err_t rtc_gpio_pullup_en(gpio_num_t pin)
{
    assert(pin == BOARD_SENSOR_INT);
    return ESP_OK;
}

esp_err_t rtc_gpio_wakeup_enable(gpio_num_t pin, int intr_type)
{
    assert(pin == BOARD_SENSOR_INT && intr_type == GPIO_INTR_LOW_LEVEL);
    state.rtc_wakeup = true;
    return ESP_OK;
}

esp_err_t rtc_gpio_wakeup_disable(gpio_num_t pin)
{
    assert(pin == BOARD_SENSOR_INT);
    state.rtc_wakeup = false;
    return ESP_OK;
}

int rtc_gpio_get_level(gpio_num_t pin)
{
    assert(pin == BOARD_SENSOR_INT && state.rtc_inited);
    return state.rtc_level;
}

esp_err_t rtc_gpio_hold_dis(gpio_num_t pin)
{
    (void)pin;
    return ESP_OK;
}

esp_err_t ulp_lp_core_load_binary(const uint8_t *program_binary, size_t program_size)
{
    assert(program_binary != NULL && program_size == 1);
    state.loaded = state.fail_load == ESP_OK;
    return state.fail_load;
}

esp_err_t ulp_lp_core_run(ulp_lp_core_cfg_t *cfg)
{
    assert(cfg != NULL && cfg->wakeup_source == ULP_LP_CORE_WAKEUP_SOURCE_LP_IO);
    state.running = state.fail_run == ESP_OK;
    return state.fail_run;
}

void ulp_lp_core_stop(void)
{
    state.loaded = false;
    state.running = false;
}

esp_err_t esp_sleep_enable_ulp_wakeup(void)
{
    state.ulp_armed = state.fail_enable == ESP_OK;
    return state.fail_enable;
}

esp_err_t esp_sleep_disable_wakeup_source(esp_sleep_source_t source)
{
    assert(source == ESP_SLEEP_WAKEUP_ALL);
    assert(state.ulp_armed);
    state.wakeup_cleared = true;
    state.ulp_armed = false;
    return ESP_OK;
}

uint64_t esp_sleep_get_ext1_wakeup_status(void)
{
    return 0;
}

uint32_t esp_sleep_get_wakeup_causes(void)
{
    return state.causes;
}

const char *esp_err_to_name(esp_err_t error)
{
    return error == ESP_OK ? "ESP_OK" : "error";
}

esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus,
                                    const i2c_device_config_t *config,
                                    i2c_master_dev_handle_t *out)
{
    assert(bus == &state && config->device_address == BOARD_IMU_ADDRESS);
    *out = bus;
    return ESP_OK;
}

esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t device)
{
    assert(device == &state && state.read_status);
    return ESP_OK;
}

esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t device,
                                      const uint8_t *out, size_t out_size,
                                      uint8_t *in, size_t in_size, int timeout_ms)
{
    assert(device == &state && out_size == 1 && in_size == 1 && timeout_ms > 0);
    assert(*out == BMI2_INT_STATUS_0_ADDR && !state.read_status);
    *in = BMI270_WRIST_WAKE_UP_STATUS_MASK;
    state.read_status = true;
    return ESP_OK;
}

static void _assert_filter_stopped(void)
{
    assert(!state.loaded && !state.running && !state.rtc_inited && !state.rtc_wakeup && !state.ulp_armed);
}

int main(void)
{
    _reset_state();
    uint64_t mask = MASK_HOME | MASK_WRIST;
    assert(bsp_mosaico_prepare_deep_sleep(&mask) == ESP_OK && mask == MASK_HOME);
    assert(state.holds == HOLDS_MASK && state.loaded && state.running);
    assert(state.rtc_inited && state.rtc_wakeup && state.ulp_armed && !state.wakeup_cleared);
    bsp_mosaico_abort_deep_sleep();
    assert(state.wakeup_cleared && state.holds == 0);
    _assert_filter_stopped();

    for (int stage = 0; stage < 3; stage++)
    {
        _reset_state();
        state.fail_load = stage == 0 ? ESP_FAIL : ESP_OK;
        state.fail_run = stage == 1 ? ESP_ERR_INVALID_STATE : ESP_OK;
        state.fail_enable = stage == 2 ? ESP_FAIL : ESP_OK;
        mask = MASK_HOME | MASK_WRIST;
        assert(bsp_mosaico_prepare_deep_sleep(&mask) == ESP_OK);
        assert(mask == (MASK_HOME | MASK_WRIST) && state.holds == HOLDS_MASK);
        _assert_filter_stopped();
        bsp_mosaico_abort_deep_sleep();
        assert(state.holds == 0 && !state.wakeup_cleared);
    }

    _reset_state();
    assert(bsp_mosaico_prepare_deep_sleep(NULL) == ESP_ERR_INVALID_ARG);
    mask = MASK_WRIST;
    assert(bsp_mosaico_prepare_deep_sleep(&mask) == ESP_ERR_INVALID_ARG);
    assert(mask == MASK_WRIST && state.holds == 0 && !state.loaded);
    state.sensor_level = 0;
    mask = MASK_HOME | MASK_WRIST;
    assert(bsp_mosaico_prepare_deep_sleep(&mask) == ESP_ERR_INVALID_STATE);
    assert(mask == (MASK_HOME | MASK_WRIST) && state.holds == 0 && !state.loaded);
    state.sensor_level = 1;
    state.rtc_level = 0;
    mask = MASK_HOME | MASK_WRIST;
    assert(bsp_mosaico_prepare_deep_sleep(&mask) == ESP_ERR_INVALID_STATE);
    assert(mask == (MASK_HOME | MASK_WRIST) && state.holds == 0);
    _assert_filter_stopped();

    _reset_state();
    mask = MASK_HOME;
    assert(bsp_mosaico_prepare_deep_sleep(&mask) == ESP_OK);
    assert(mask == MASK_HOME && state.holds == HOLDS_MASK && !state.wakeup_cleared);
    _assert_filter_stopped();
    bsp_mosaico_abort_deep_sleep();
    assert(state.holds == 0 && !state.wakeup_cleared);

    board_sleep_wake(&state);
    assert(!state.read_status);
    state.causes = BIT(ESP_SLEEP_WAKEUP_ULP);
    board_sleep_wake(&state);
    assert(state.read_status);
    return 0;
}
