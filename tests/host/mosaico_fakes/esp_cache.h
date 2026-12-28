#ifndef __ESP_CACHE_H__
#define __ESP_CACHE_H__

#include <stddef.h>
#include "esp_err.h"

#define ESP_CACHE_MSYNC_FLAG_INVALIDATE (1 << 0)
#define ESP_CACHE_MSYNC_FLAG_DIR_C2M (1 << 1)

esp_err_t esp_cache_msync(void *, size_t, int);

#endif /* __ESP_CACHE_H__ */
