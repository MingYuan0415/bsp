#ifndef __BENCH_RTC_H__
#define __BENCH_RTC_H__

#include "bsp_hal.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct bench_rtc
{
    i2c_master_dev_handle_t device;
    const bsp_rtc_ops_t *rtc;
    uint8_t fields[5];
    bool all_disabled;
} bench_rtc_t;

esp_err_t bench_rtc_snapshot(bench_rtc_t *snapshot, struct tm *now);
esp_err_t bench_rtc_verify(const bench_rtc_t *snapshot);
esp_err_t bench_rtc_restore(const bench_rtc_t *snapshot);

#ifdef __cplusplus
}
#endif
#endif /* __BENCH_RTC_H__ */
