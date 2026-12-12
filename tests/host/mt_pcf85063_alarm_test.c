#include "mt_pcf85063.h"
#include "bench_rtc.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "freertos/semphr.h"

#define TEST_REG_CONTROL_2     0x01U
#define TEST_REG_ALARM_SECONDS 0x0BU
#define TEST_CTRL2_AIE         (1U << 7)
#define TEST_CTRL2_AF          (1U << 6)

struct fake_rtc_i2c_bus
{
    bool valid;
};

struct fake_rtc_i2c_device
{
    uint8_t registers[256];
    uint16_t address;
    uint32_t clock_hz;
    uint8_t fail_write_address;
    bool fail_next_write;
    bool removed;
    bool corrupt;
};

struct fake_rtc_semaphore
{
    bool created;
};

static struct fake_rtc_i2c_device s_device;
static struct fake_rtc_semaphore s_semaphore;
static unsigned s_writes;
static int s_fail_read = -1;
static esp_err_t s_read_error = ESP_FAIL;

esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus,
                                    const i2c_device_config_t *config,
                                    i2c_master_dev_handle_t *out_device)
{
    assert(bus != NULL && config != NULL && out_device != NULL);
    s_device.address = config->device_address;
    s_device.clock_hz = config->scl_speed_hz;
    *out_device = &s_device;
    return ESP_OK;
}

esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t device)
{
    assert(device == &s_device);
    s_device.removed = true;
    return ESP_OK;
}

esp_err_t i2c_master_transmit(i2c_master_dev_handle_t device,
                              const uint8_t *data, size_t size,
                              int timeout_ms)
{
    assert(device == &s_device && data != NULL);
    assert(size >= 2U && size <= 8U && timeout_ms == 20);
    ++s_writes;
    if (s_device.fail_next_write && data[0] == s_device.fail_write_address)
    {
        s_device.fail_next_write = false;
        return ESP_FAIL;
    }
    memcpy(&s_device.registers[data[0]], &data[1], size - 1U);
    return ESP_OK;
}

esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t device,
                                      const uint8_t *write_data,
                                      size_t write_size,
                                      uint8_t *read_data,
                                      size_t read_size,
                                      int timeout_ms)
{
    assert(device == &s_device && write_data != NULL && write_size == 1U);
    assert(read_data != NULL && timeout_ms == 20);
    if (write_data[0] == s_fail_read)
    {
        return s_read_error;
    }
    memcpy(read_data, &s_device.registers[write_data[0]], read_size);
    if (s_device.corrupt && write_data[0] == 4)
    {
        read_data[0] ^= 1;
    }
    return ESP_OK;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void)
{
    s_semaphore.created = true;
    return &s_semaphore;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks)
{
    assert(semaphore == &s_semaphore && semaphore->created);
    assert(ticks == portMAX_DELAY);
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    assert(semaphore == &s_semaphore && semaphore->created);
    return pdTRUE;
}

void vSemaphoreDelete(SemaphoreHandle_t semaphore)
{
    assert(semaphore == &s_semaphore && semaphore->created);
    semaphore->created = false;
}

static mt_pcf85063_t *s_rtc;
static bool s_line;

static esp_err_t _read_time(struct tm *now)
{
    return mt_pcf85063_get_time(s_rtc, now);
}

static esp_err_t _status(bsp_rtc_alarm_status_t *status)
{
    mt_pcf85063_alarm_status_t value;
    esp_err_t result = mt_pcf85063_alarm_get_status(s_rtc, &value);
    if (result == ESP_OK)
    {
        status->enabled = value.enabled;
        status->pending = value.pending;
    }
    return result;
}

static esp_err_t _line(bool *active)
{
    *active = s_line;
    return ESP_OK;
}

static esp_err_t _disable(void)
{
    return mt_pcf85063_alarm_disable(s_rtc);
}

static esp_err_t _clear(void)
{
    return mt_pcf85063_alarm_clear(s_rtc);
}

static void _test_bench_restore(mt_pcf85063_t *rtc)
{
    s_rtc = rtc;
    const bsp_rtc_ops_t ops = {.read = _read_time, .alarm_disable = _disable,
                               .alarm_clear = _clear, .alarm_get_status = _status, .alarm_poll_interrupt = _line
                              };
    bench_rtc_t saved = {.device = &s_device, .rtc = &ops};
    struct tm now;
    const unsigned writes = s_writes;
    for (unsigned i = 1; i < 4; ++i)
    {
        s_device.registers[1] = i << 6;
        assert(bench_rtc_snapshot(&saved, &now) == ESP_ERR_INVALID_STATE);
    }
    s_device.registers[1] = 0x30;
    s_line = true;
    assert(bench_rtc_snapshot(&saved, &now) == ESP_ERR_INVALID_STATE);
    s_line = false;
    s_fail_read = TEST_REG_ALARM_SECONDS;
    assert(bench_rtc_snapshot(&saved, &now) == ESP_FAIL);
    s_fail_read = -1;
    s_device.registers[0] = 0x20;
    assert(bench_rtc_snapshot(&saved, &now) == ESP_ERR_INVALID_STATE);
    s_device.registers[0] = 0;
    assert(s_writes == writes);
    const uint8_t original[] = {0x81, 0x82, 0x83, 0x84, 0x85};
    memcpy(&s_device.registers[TEST_REG_ALARM_SECONDS], original, sizeof(original));
    assert(bench_rtc_snapshot(&saved, &now) == ESP_OK && saved.all_disabled);
    const mt_pcf85063_alarm_config_t config = {.match_second = true, .second = 2};
    assert(mt_pcf85063_alarm_configure(rtc, &config) == ESP_OK);
    s_device.registers[1] |= TEST_CTRL2_AF;
    s_device.fail_next_write = true;
    s_device.fail_write_address = TEST_REG_ALARM_SECONDS;
    assert(bench_rtc_restore(&saved) == ESP_OK);
    assert(s_device.registers[1] == 0x30 && !s_device.fail_next_write);
    assert(memcmp(&s_device.registers[TEST_REG_ALARM_SECONDS], original, sizeof(original)) == 0);
    s_device.registers[TEST_REG_ALARM_SECONDS] = 0x05;
    assert(bench_rtc_verify(&saved) == ESP_ERR_INVALID_RESPONSE);
    assert(bench_rtc_snapshot(&saved, &now) == ESP_OK && !saved.all_disabled);
    s_fail_read = TEST_REG_ALARM_SECONDS;
    const unsigned attempts = s_writes;
    assert(bench_rtc_restore(&saved) == ESP_FAIL && s_writes == attempts + 6);
    s_fail_read = -1;
    assert(bench_rtc_verify(&saved) == ESP_OK);
}

int main(void)
{
    memset(&s_device, 0, sizeof(s_device));
    struct fake_rtc_i2c_bus bus = {.valid = true};
    mt_pcf85063_t *rtc = NULL;
    assert(mt_pcf85063_create(&bus, &rtc) == ESP_OK);
    assert(rtc != NULL && mt_pcf85063_is_ready(rtc));
    assert(s_device.address == 0x51U && s_device.clock_hz == 100000U);

    const struct tm valid = {.tm_year = 126, .tm_mon = 11, .tm_mday = 12, .tm_hour = 13};
    struct tm readback = {0};
    assert(mt_pcf85063_set_time(rtc, &valid) == ESP_OK);
    const mt_pcf85063_alarm_config_t config =
    {
        .match_second = true,
        .second = 5U,
        .match_hour = true,
        .hour = 23U,
        .match_day = true,
        .day = 31U,
    };
    const unsigned before = s_writes;
    s_device.registers[1] = 0xF0;
    const uint8_t modes[] = {0x20, 0x02, 0x80};
    for (size_t i = 0; i < sizeof(modes); ++i)
    {
        assert(mt_pcf85063_destroy(rtc) == ESP_OK);
        s_device.registers[0] = modes[i];
        assert(mt_pcf85063_create(&bus, &rtc) == ESP_OK);
        assert(mt_pcf85063_get_time(rtc, &readback) == ESP_ERR_INVALID_STATE);
        assert(s_device.registers[0] == modes[i]);
        assert(mt_pcf85063_alarm_configure(rtc, &config) == ESP_ERR_INVALID_STATE);
    }
    s_device.registers[0] = 0;
    const uint8_t bad_calendar[][2] = {{4, 0x80}, {5, 0x1a}, {7, 0x32}, {8, 7}, {9, 0x13}};
    for (size_t i = 0; i < sizeof(bad_calendar) / sizeof(bad_calendar[0]); ++i)
    {
        uint8_t *field = &s_device.registers[bad_calendar[i][0]];
        const uint8_t saved = *field;
        *field = bad_calendar[i][1];
        assert(mt_pcf85063_alarm_configure(rtc, &config) == ESP_ERR_INVALID_STATE);
        *field = saved;
    }
    for (s_fail_read = 0; s_fail_read <= 4; s_fail_read += 4)
    {
        assert(mt_pcf85063_alarm_configure(rtc, &config) == ESP_FAIL);
        s_read_error = ESP_ERR_INVALID_RESPONSE;
        assert(mt_pcf85063_alarm_configure(rtc, &config) == ESP_ERR_INVALID_RESPONSE);
        s_read_error = ESP_FAIL;
    }
    s_fail_read = -1;
    assert(s_writes == before && s_device.registers[1] == 0xF0);
    s_device.registers[0] = 0x20;
    assert(mt_pcf85063_alarm_disable(rtc) == ESP_OK);
    assert(mt_pcf85063_alarm_clear(rtc) == ESP_OK);
    assert(s_device.registers[1] == 0x30);
    s_device.fail_write_address = 4;
    s_device.fail_next_write = true;
    assert(mt_pcf85063_set_time(rtc, &valid) == ESP_FAIL);
    assert((s_device.registers[0] & 0x20) != 0);
    s_device.corrupt = true;
    assert(mt_pcf85063_set_time(rtc, &valid) == ESP_ERR_INVALID_RESPONSE);
    assert((s_device.registers[0] & 0x20) != 0);
    s_device.corrupt = false;
    assert(mt_pcf85063_set_time(rtc, &valid) == ESP_OK);
    assert(mt_pcf85063_get_time(rtc, &readback) == ESP_OK && readback.tm_hour == 13);

    const mt_pcf85063_alarm_config_t invalid = {0};
    assert(mt_pcf85063_alarm_configure(rtc, &invalid) ==
           ESP_ERR_INVALID_ARG);

    s_device.registers[TEST_REG_CONTROL_2] = 0x70U;
    assert(mt_pcf85063_alarm_configure(rtc, &config) == ESP_OK);
    assert(s_device.registers[TEST_REG_CONTROL_2] == 0xB0U);
    assert(s_device.registers[TEST_REG_ALARM_SECONDS] == 0x05U);
    assert(s_device.registers[TEST_REG_ALARM_SECONDS + 1U] == 0x80U);
    assert(s_device.registers[TEST_REG_ALARM_SECONDS + 2U] == 0x23U);
    assert(s_device.registers[TEST_REG_ALARM_SECONDS + 3U] == 0x31U);
    assert(s_device.registers[TEST_REG_ALARM_SECONDS + 4U] == 0x80U);

    mt_pcf85063_alarm_status_t status;
    assert(mt_pcf85063_alarm_get_status(rtc, &status) == ESP_OK);
    assert(status.enabled && !status.pending);
    s_device.registers[TEST_REG_CONTROL_2] |= TEST_CTRL2_AF;
    assert(mt_pcf85063_alarm_get_status(rtc, &status) == ESP_OK);
    assert(status.enabled && status.pending);
    assert(mt_pcf85063_alarm_clear(rtc) == ESP_OK);
    assert(s_device.registers[TEST_REG_CONTROL_2] == 0xB0U);
    assert(mt_pcf85063_alarm_disable(rtc) == ESP_OK);
    assert(s_device.registers[TEST_REG_CONTROL_2] == 0x30U);

    s_device.registers[TEST_REG_CONTROL_2] =
        TEST_CTRL2_AIE | TEST_CTRL2_AF | 0x30U;
    s_device.fail_write_address = TEST_REG_ALARM_SECONDS;
    s_device.fail_next_write = true;
    assert(mt_pcf85063_alarm_configure(rtc, &config) == ESP_FAIL);
    assert(s_device.registers[TEST_REG_CONTROL_2] == 0x30U);

    _test_bench_restore(rtc);
    assert(mt_pcf85063_destroy(rtc) == ESP_OK);
    assert(s_device.removed);
    puts("PCF85063 alarm regression passed");
    return 0;
}
