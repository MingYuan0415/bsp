#ifndef __BOARD_SD_CONFIG_H__
#define __BOARD_SD_CONFIG_H__

#include <stdbool.h>
#include <stddef.h>
#include "esp_vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

/* IDF 6.1 FatFs stores the VFS lookup key with strlcpy(buf, path,
 * sizeof(buf) - 1). A truncated key makes unregister_path miss its owner. */
static inline bool board_sd_path_valid(const char *path)
{
    if (path == NULL || path[0] != '/')
    {
        return false;
    }
    for (size_t length = 1; length <= ESP_VFS_PATH_MAX - 2U; ++length)
    {
        if (path[length] == 0)
        {
            return path[length - 1U] != '/';
        }
    }
    return false;
}

static inline bool board_sd_volume_allocation_unit_valid(size_t size)
{
    return size == 0U || (size >= 512U && size <= 65536U &&
                          (size & (size - 1U)) == 0U);
}

#ifdef __cplusplus
}
#endif
#endif /* __BOARD_SD_CONFIG_H__ */
