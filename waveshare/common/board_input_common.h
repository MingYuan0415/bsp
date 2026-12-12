#ifndef __BOARD_INPUT_COMMON_H__
#define __BOARD_INPUT_COMMON_H__

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Start the shared sampler after board-specific prerequisites are ready. */
esp_err_t board_input_start(void);
/** Read the board-specific power key in the input task. */
esp_err_t board_input_read_power(bool *active);

#ifdef __cplusplus
}
#endif

#endif /* __BOARD_INPUT_COMMON_H__ */
