#ifndef __SDSPI_FAKE_VFS_H__
#define __SDSPI_FAKE_VFS_H__
#include "esp_err.h"
#define ESP_VFS_PATH_MAX 15
esp_err_t esp_vfs_unregister(const char *path);
#endif
