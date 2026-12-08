#include <array>
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>

/* XPowersLib evaluates these macros in its host build as well. */
#define ESP_IDF_VERSION 0
#define ESP_IDF_VERSION_VAL(major, minor, patch) (0)
#define XPOWERS_CHIP_AXP2101
#include "XPowersLib.h"

#include "freertos/semphr.h"
#include "board_power.h"
#include "mt_axp2101.h"

struct fake_i2c_bus
{
    int unused;
};

struct fake_i2c_device
{
    int unused;
};

struct fake_semaphore
{
    int unused;
};

struct board_tca9554
{
    int unused;
};

static std::array<uint8_t, 256> s_registers;
static fake_i2c_bus s_i2c_bus;
static fake_i2c_device s_i2c_device;
static esp_err_t s_remove_result = ESP_OK;

esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus,
                                    const i2c_device_config_t *config,
                                    i2c_master_dev_handle_t *out_device)
{
    if (bus != &s_i2c_bus || config == nullptr || out_device == nullptr ||
            config->device_address != AXP2101_SLAVE_ADDRESS)
    {
        return ESP_ERR_INVALID_ARG;
    }
    *out_device = &s_i2c_device;
    return ESP_OK;
}

esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t device)
{
    return device == &s_i2c_device ? s_remove_result : ESP_ERR_INVALID_ARG;
}

esp_err_t board_tca9554_get_input_level(board_tca9554_t *device,
                                        uint8_t pin_mask,
                                        uint8_t *level_mask)
{
    (void)device;
    (void)pin_mask;
    if (level_mask == nullptr)
    {
        return ESP_ERR_INVALID_ARG;
    }
    *level_mask = 0U;
    return ESP_OK;
}

esp_err_t i2c_master_transmit(i2c_master_dev_handle_t device,
                              const uint8_t *data, size_t size,
                              int timeout_ms)
{
    (void)timeout_ms;
    if (device != &s_i2c_device || data == nullptr || size < 2U ||
            static_cast<size_t>(data[0]) + size - 1U > s_registers.size())
    {
        return ESP_ERR_INVALID_ARG;
    }
    memcpy(&s_registers[data[0]], &data[1], size - 1U);
    return ESP_OK;
}

esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t device,
                                      const uint8_t *write_data,
                                      size_t write_size,
                                      uint8_t *read_data,
                                      size_t read_size,
                                      int timeout_ms)
{
    (void)timeout_ms;
    if (device != &s_i2c_device || write_data == nullptr ||
            write_size != 1U || read_data == nullptr ||
            static_cast<size_t>(write_data[0]) + read_size > s_registers.size())
    {
        return ESP_ERR_INVALID_ARG;
    }
    memcpy(read_data, &s_registers[write_data[0]], read_size);
    return ESP_OK;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    static fake_semaphore semaphore;
    return &semaphore;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks)
{
    (void)semaphore;
    (void)ticks;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    (void)semaphore;
    return pdTRUE;
}

void vSemaphoreDelete(SemaphoreHandle_t semaphore)
{
    (void)semaphore;
}

static mt_axp2101_t *_create_board_pmu(void)
{
    s_registers.fill(0);
    s_registers[XPOWERS_AXP2101_IC_TYPE] = XPOWERS_AXP2101_CHIP_ID;
    mt_axp2101_t *device = nullptr;
    assert(mt_axp2101_create(&s_i2c_bus, &device) == ESP_OK);
    assert(device != nullptr);
    return device;
}

static void _test_board_irq_status_byte_order(void)
{
    mt_axp2101_t *device = _create_board_pmu();
    s_registers[XPOWERS_AXP2101_INTSTS1] = 0U;
    s_registers[XPOWERS_AXP2101_INTSTS2] = 0U;
    s_registers[XPOWERS_AXP2101_INTSTS3] = (1U << 3) | (1U << 4);

    uint32_t status = 0U;
    assert(mt_axp2101_get_irq_status(device, &status) == ESP_OK);
    assert(status == (MT_AXP2101_IRQ_CHARGE_START |
                      MT_AXP2101_IRQ_CHARGE_DONE));
    assert(mt_axp2101_destroy(device) == ESP_OK);
}

static void _test_board_precharge_range(void)
{
    mt_axp2101_t *device = _create_board_pmu();
    mt_axp2101_profile_t profile = {};
    mt_axp2101_profile_init_default(&profile);

    profile.precharge_current_ma = 75U;
    assert(mt_axp2101_apply_profile(device, &profile) == ESP_OK);
    assert((s_registers[XPOWERS_AXP2101_IPRECHG_SET] & 0x03U) == 0x03U);
    assert((s_registers[XPOWERS_AXP2101_CHARGE_GAUGE_WDT_CTRL] &
            ((1U << 3U) | (1U << 1U))) ==
           ((1U << 3U) | (1U << 1U)));

    s_registers[XPOWERS_AXP2101_IPRECHG_SET] = 0xA2U;
    profile.precharge_current_ma = 100U;
    assert(mt_axp2101_apply_profile(device, &profile) == ESP_ERR_INVALID_ARG);
    assert(s_registers[XPOWERS_AXP2101_IPRECHG_SET] == 0xA2U);
    assert(mt_axp2101_destroy(device) == ESP_OK);
}

static void _test_board_power_cleanup_ownership(void)
{
    s_registers.fill(0);
    s_registers[XPOWERS_AXP2101_IC_TYPE] = XPOWERS_AXP2101_CHIP_ID;
    assert(!board_power_has_resources());
    assert(board_power_init(&s_i2c_bus) == ESP_OK);
    assert(board_power_has_resources());

    s_remove_result = ESP_FAIL;
    assert(board_power_deinit() == ESP_FAIL);
    assert(board_power_has_resources());

    s_remove_result = ESP_OK;
    assert(board_power_deinit() == ESP_OK);
    assert(!board_power_has_resources());
}

int main(void)
{
    _test_board_irq_status_byte_order();
    _test_board_precharge_range();
    _test_board_power_cleanup_ownership();
    return 0;
}
