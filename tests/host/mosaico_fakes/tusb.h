#pragma once
#include <stdbool.h>
#include <stdint.h>

bool tud_inited(void);
bool tud_disconnect(void);
bool tud_connect(void);
bool tud_mounted(void);
bool tud_cdc_n_connected(uint8_t itf);
