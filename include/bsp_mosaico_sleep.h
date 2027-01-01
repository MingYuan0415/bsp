#ifndef __BSP_MOSAICO_SLEEP_H__
#define __BSP_MOSAICO_SLEEP_H__

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Hold board power through deep sleep and arm the optional wrist filter.
 * @param[in,out] ext1_mask Enabled inputs. GPIO2 stays on EXT1 if the LP filter cannot start.
 * @return ESP_OK when ready, or a hardware error with all changes rolled back.
 */
esp_err_t bsp_mosaico_prepare_deep_sleep(uint64_t *ext1_mask);

/** @brief Release power holds and the optional LP program after a rejected entry. */
void bsp_mosaico_abort_deep_sleep(void);

#ifdef __cplusplus
}
#endif

#endif /* __BSP_MOSAICO_SLEEP_H__ */
