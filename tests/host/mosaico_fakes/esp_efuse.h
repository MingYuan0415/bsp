#pragma once
#include <stddef.h>
#include "esp_err.h"

esp_err_t esp_efuse_read_field_blob(int field, void *value, size_t bits);
