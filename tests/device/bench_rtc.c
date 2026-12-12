/* Standalone bench only. No runtime service may share this RTC handle. */
#include <string.h>
#include "bench_rtc.h"

#define ALARM_FIRST 0x0BU
#define ALARM_DISABLED 0x80U

static esp_err_t _idle(const bsp_rtc_ops_t *rtc)
{
    bsp_rtc_alarm_status_t status;
    bool active = false;
    esp_err_t result = rtc->alarm_get_status(&status);
    if (result == ESP_OK)
    {
        result = rtc->alarm_poll_interrupt(&active);
    }
    if (result != ESP_OK)
    {
        return result;
    }
    return status.enabled || status.pending || active ? ESP_ERR_INVALID_STATE : ESP_OK;
}

static esp_err_t _read_fields(const bench_rtc_t *snapshot, uint8_t *fields)
{
    const uint8_t address = ALARM_FIRST;
    return i2c_master_transmit_receive(snapshot->device, &address, 1, fields,
                                       sizeof(snapshot->fields), 20);
}

esp_err_t bench_rtc_snapshot(bench_rtc_t *snapshot, struct tm *now)
{
    if (!snapshot->device || !snapshot->rtc)
    {
        return ESP_ERR_NOT_SUPPORTED;
    }
    esp_err_t result = snapshot->rtc->read(now);
    if (result == ESP_OK)
    {
        result = _read_fields(snapshot, snapshot->fields);
    }
    if (result != ESP_OK)
    {
        return result;
    }
    snapshot->all_disabled = true;
    for (size_t i = 0; i < sizeof(snapshot->fields); ++i)
    {
        if (!(snapshot->fields[i] & ALARM_DISABLED))
        {
            snapshot->all_disabled = false;
        }
    }
    return _idle(snapshot->rtc);
}

esp_err_t bench_rtc_verify(const bench_rtc_t *snapshot)
{
    uint8_t fields[sizeof(snapshot->fields)];
    esp_err_t result = _read_fields(snapshot, fields);
    if (result != ESP_OK)
    {
        return result;
    }
    if (memcmp(fields, snapshot->fields, sizeof(fields)) != 0)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }
    return _idle(snapshot->rtc);
}

esp_err_t bench_rtc_restore(const bench_rtc_t *snapshot)
{
    uint8_t message[1 + sizeof(snapshot->fields)] = {ALARM_FIRST};
    memcpy(message + 1, snapshot->fields, sizeof(snapshot->fields));
    esp_err_t result = ESP_FAIL;
    for (unsigned attempt = 0; attempt < 3; ++attempt)
    {
        /* Disable before restoring the original match. Clear again afterwards
         * in case the test seconds matched while AIE was off. */
        result = snapshot->rtc->alarm_disable();
        if (result == ESP_OK)
        {
            result = i2c_master_transmit(snapshot->device, message, sizeof(message), 20);
        }
        if (result == ESP_OK)
        {
            result = snapshot->rtc->alarm_clear();
        }
        if (result == ESP_OK)
        {
            result = bench_rtc_verify(snapshot);
        }
        if (result == ESP_OK)
        {
            break;
        }
    }
    return result;
}
