#ifndef __ULP_LP_CORE_H__
#define __ULP_LP_CORE_H__

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#define ULP_LP_CORE_WAKEUP_SOURCE_LP_IO (1U << 2)

typedef struct
{
    uint32_t wakeup_source;
} ulp_lp_core_cfg_t;

void ulp_lp_core_stop(void);
esp_err_t ulp_lp_core_load_binary(const uint8_t *program_binary, size_t program_size);
esp_err_t ulp_lp_core_run(ulp_lp_core_cfg_t *cfg);

#endif /* __ULP_LP_CORE_H__ */
