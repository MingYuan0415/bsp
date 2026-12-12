#ifndef __SDMMC_HOST_H__
#define __SDMMC_HOST_H__
#include "driver/sdspi_host.h"

#ifdef __cplusplus
extern "C" {
#endif
#define SDMMC_SLOT_NO_CD (-1)
#define SDMMC_SLOT_NO_WP (-1)
#define SDMMC_HOST_DEFAULT() SDSPI_HOST_DEFAULT()
typedef struct
{
    int cd, wp, width, flags;
} sdmmc_slot_config_t;
esp_err_t sdmmc_host_init(void);
esp_err_t sdmmc_host_is_slot_set_to_uhs1(int slot, bool *is_uhs1);
esp_err_t sdmmc_host_init_slot(int slot, const sdmmc_slot_config_t *config);
esp_err_t sdmmc_host_deinit_slot(int slot);
esp_err_t sdmmc_host_set_cclk_always_on(int slot, bool on);
typedef struct
{
    bool host_initialized;
    int num_of_init_slots;
} sdmmc_host_state_t;
esp_err_t sdmmc_host_get_state(sdmmc_host_state_t *state);
esp_err_t sdmmc_host_deinit(void);

#ifdef __cplusplus
}
#endif

#endif /* __SDMMC_HOST_H__ */
