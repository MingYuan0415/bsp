#define DBG_TAG "mosaico_sleep"
#include "mt_log.h"

#include "bsp_mosaico_sleep.h"
#include "board_init.h"
#include "bmi270_api.h"
#include "driver/gpio.h"
#include "driver/rtc_io.h"
#include "esp_sleep.h"

#if CONFIG_MOSAICO_LP_WRIST_FILTER
#include "ulp_lp_core.h"

extern const uint8_t s_program_start[] asm("_binary_mosaico_wrist_bin_start");
extern const uint8_t s_program_end[] asm("_binary_mosaico_wrist_bin_end");
static bool s_filter;

static void _stop_filter(void)
{
    ulp_lp_core_stop();
    rtc_gpio_wakeup_disable(BOARD_SENSOR_INT);
    rtc_gpio_deinit(BOARD_SENSOR_INT);
    s_filter = false;
}

static esp_err_t _start_filter(void)
{
    esp_err_t result = ulp_lp_core_load_binary(s_program_start, s_program_end - s_program_start);
    if (result != ESP_OK)
    {
        return result;
    }
    result = rtc_gpio_init(BOARD_SENSOR_INT);
    if (result == ESP_OK)
    {
        result = rtc_gpio_set_direction(BOARD_SENSOR_INT, RTC_GPIO_MODE_INPUT_ONLY);
    }
    if (result == ESP_OK)
    {
        result = rtc_gpio_pullup_en(BOARD_SENSOR_INT);
    }
    if (result == ESP_OK)
    {
        /* S31 RTC IO supports level wake. The BMI270 latches INT1 low. */
        result = rtc_gpio_wakeup_enable(BOARD_SENSOR_INT, GPIO_INTR_LOW_LEVEL);
    }
    if (result == ESP_OK)
    {
        ulp_lp_core_cfg_t config = {.wakeup_source = ULP_LP_CORE_WAKEUP_SOURCE_LP_IO};
        result = ulp_lp_core_run(&config);
    }
    return result == ESP_OK ? esp_sleep_enable_ulp_wakeup() : result;
}
#endif

void bsp_mosaico_abort_deep_sleep(void)
{
#if CONFIG_MOSAICO_LP_WRIST_FILTER
    if (s_filter)
    {
        /* IDF 6.1 can clear the LP Core trigger only via ALL. The manual
         * worker has removed EXT1 and both radio drivers are stopped here. */
        esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
        _stop_filter();
    }
#endif
    gpio_hold_dis(BOARD_RAIL_GPIO);
    gpio_hold_dis(BOARD_SHUTDOWN_GPIO);
}

esp_err_t bsp_mosaico_prepare_deep_sleep(uint64_t *ext1_mask)
{
    const uint64_t wrist = UINT64_C(1) << BOARD_SENSOR_INT;
    if (!ext1_mask || !(*ext1_mask & (UINT64_C(1) << BOARD_INPUT_HOME_GPIO)))
    {
        return ESP_ERR_INVALID_ARG;
    }
    if ((*ext1_mask & wrist) && !gpio_get_level(BOARD_SENSOR_INT))
    {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t result = gpio_hold_en(BOARD_RAIL_GPIO);
    if (result == ESP_OK)
    {
        result = gpio_hold_en(BOARD_SHUTDOWN_GPIO);
    }
#if CONFIG_MOSAICO_LP_WRIST_FILTER
    if (result == ESP_OK && (*ext1_mask & wrist))
    {
        const esp_err_t filter = _start_filter();
        if (filter != ESP_OK)
        {
            /* EXT1 can still monitor the same line after returning it to GPIO. */
            _stop_filter();
            LOG_W("LP wrist filter unavailable (%d), using EXT1", (int)filter);
        }
        s_filter = filter == ESP_OK;
        if (!(s_filter ? rtc_gpio_get_level(BOARD_SENSOR_INT) : gpio_get_level(BOARD_SENSOR_INT)))
        {
            result = ESP_ERR_INVALID_STATE;
        }
        else if (s_filter)
        {
            *ext1_mask &= ~wrist;
        }
    }
#endif
    if (result != ESP_OK)
    {
        bsp_mosaico_abort_deep_sleep();
    }
    return result;
}

void board_sleep_wake(i2c_master_bus_handle_t bus)
{
    const uint64_t mask = esp_sleep_get_ext1_wakeup_status();
    const bool sensor = (mask & (UINT64_C(1) << BOARD_SENSOR_INT)) ||
                        (esp_sleep_get_wakeup_causes() & BIT(ESP_SLEEP_WAKEUP_ULP));
#if CONFIG_MOSAICO_LP_WRIST_FILTER
    _stop_filter();
#endif
    rtc_gpio_hold_dis(BOARD_INPUT_HOME_GPIO);
    rtc_gpio_deinit(BOARD_INPUT_HOME_GPIO);
    rtc_gpio_hold_dis(BOARD_SENSOR_INT);
    rtc_gpio_deinit(BOARD_SENSOR_INT);
    if (!sensor)
    {
        return;
    }
    /* Read before bmi270_sensor_create resets the chip. Both magnetometers
     * share GPIO2 and must never be reported as a confirmed wrist raise. */
    const i2c_device_config_t config =
    {
        .device_address = BOARD_IMU_ADDRESS,
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t device;
    esp_err_t result = i2c_master_bus_add_device(bus, &config, &device);
    uint8_t status = 0;
    if (result == ESP_OK)
    {
        const uint8_t reg = BMI2_INT_STATUS_0_ADDR;
        result = i2c_master_transmit_receive(device, &reg, 1, &status, 1, 50);
        i2c_master_bus_rm_device(device);
    }
    LOG_I("deep sensor wake wrist=%u read=%s",
          (unsigned)(result == ESP_OK && (status & BMI270_WRIST_WAKE_UP_STATUS_MASK)),
          esp_err_to_name(result));
}
