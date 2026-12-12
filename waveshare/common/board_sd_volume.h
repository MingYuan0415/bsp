#ifndef __BOARD_SD_VOLUME_H__
#define __BOARD_SD_VOLUME_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "board_sd_config.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Embedded in the transport owner. The mount path must outlive the volume. */
typedef struct board_sd_volume
{
    const char *mount_path;
    size_t allocation_unit_size;
    sdmmc_card_t card;
    FATFS *filesystem;
    BYTE drive;
    char drive_path[3];
    bool disk_registered;
    bool vfs_registered;
    bool fat_attached;
    bool mounted;
} board_sd_volume_t;

/** Release is required even after a failed mount. */
esp_err_t board_sd_volume_mount(board_sd_volume_t *volume, const char *path,
                                int max_files, size_t allocation_unit, bool recover);
esp_err_t board_sd_volume_release(board_sd_volume_t *volume);
esp_err_t board_sd_volume_format(board_sd_volume_t *volume);
esp_err_t board_sd_volume_get_space(const board_sd_volume_t *volume,
                                    uint64_t *total_bytes, uint64_t *free_bytes);

#ifdef __cplusplus
}
#endif

#endif /* __BOARD_SD_VOLUME_H__ */
