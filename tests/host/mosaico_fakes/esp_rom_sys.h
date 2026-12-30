#ifndef __MOSAICO_FAKE_ESP_ROM_SYS_H__
#define __MOSAICO_FAKE_ESP_ROM_SYS_H__

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Advance the test clock without waiting for a scheduler tick. */
void esp_rom_delay_us(uint32_t us);

#ifdef __cplusplus
}
#endif

#endif /* __MOSAICO_FAKE_ESP_ROM_SYS_H__ */
