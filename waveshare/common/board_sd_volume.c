#include <stdlib.h>
#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "board_sd_volume.h"

#define BOARD_SD_FORMAT_WORK_BYTES (4096U)

static esp_err_t _board_sd_volume_detach_fat(board_sd_volume_t *volume)
{
    volume->mounted = false;
    if (volume->fat_attached)
    {
        if (f_mount(NULL, volume->drive_path, 0U) != FR_OK)
        {
            return ESP_FAIL;
        }
        volume->fat_attached = false;
    }
    return ESP_OK;
}

esp_err_t board_sd_volume_release(board_sd_volume_t *volume)
{
    esp_err_t result = _board_sd_volume_detach_fat(volume);
    if (result != ESP_OK)
    {
        return result;
    }
    if (volume->vfs_registered)
    {
        /* IDF 6.1 unregisters the route and consumes the FatFs context even
         * on error. Never retry a consumed context or remove the route twice. */
        result = esp_vfs_fat_unregister_path(volume->mount_path);
        volume->vfs_registered = false;
        volume->filesystem = NULL;
        if (result != ESP_OK)
        {
            return result;
        }
    }
    if (volume->disk_registered)
    {
        ff_diskio_unregister(volume->drive);
        volume->disk_registered = false;
    }
    return ESP_OK;
}

static FRESULT _board_sd_volume_mount_fat(board_sd_volume_t *volume)
{
    /* f_mount registers the pointer before probing, including on failure. */
    volume->fat_attached = true;
    return f_mount(volume->filesystem, volume->drive_path, 1U);
}

static esp_err_t _board_sd_volume_create_volume(board_sd_volume_t *volume, bool partition)
{
    void *work = malloc(BOARD_SD_FORMAT_WORK_BYTES);
    if (work == NULL)
    {
        return ESP_ERR_NO_MEM;
    }
    FRESULT result = FR_OK;
    if (partition)
    {
        const LBA_t partitions[4] = {100U, 0U, 0U, 0U};
        result = f_fdisk(volume->drive, partitions, work);
    }
    if (result == FR_OK)
    {
        size_t allocation_unit = volume->allocation_unit_size;
        const size_t sector_size = volume->card.csd.sector_size;
        if (allocation_unit < sector_size)
        {
            allocation_unit = sector_size;
        }
        if (allocation_unit > sector_size * 128U)
        {
            allocation_unit = sector_size * 128U;
        }
        const MKFS_PARM options =
        {
            .fmt = FM_ANY,
            .n_fat = 2U,
            .align = 0U,
            .n_root = 0U,
            .au_size = allocation_unit,
        };
        result = f_mkfs(volume->drive_path, &options, work,
                        BOARD_SD_FORMAT_WORK_BYTES);
    }
    free(work);
    return result == FR_OK ? ESP_OK : ESP_FAIL;
}

static esp_err_t _format_and_mount(board_sd_volume_t *volume, bool partition)
{
    esp_err_t result = _board_sd_volume_detach_fat(volume);
    if (result == ESP_OK)
    {
        result = _board_sd_volume_create_volume(volume, partition);
    }
    if (result != ESP_OK)
    {
        return result;
    }
    if (_board_sd_volume_mount_fat(volume) != FR_OK)
    {
        return ESP_FAIL;
    }
    uint64_t total;
    uint64_t available;
    result = esp_vfs_fat_info(volume->mount_path, &total, &available);
    if (result != ESP_OK)
    {
        return result;
    }
    volume->mounted = total != 0U;
    return volume->mounted ? ESP_OK : ESP_FAIL;
}

esp_err_t board_sd_volume_mount(board_sd_volume_t *volume, const char *path,
                                int max_files, size_t allocation_unit, bool recover)
{
    if (volume == NULL || !board_sd_path_valid(path) || max_files <= 0 ||
            !board_sd_volume_allocation_unit_valid(allocation_unit))
    {
        return ESP_ERR_INVALID_ARG;
    }
    volume->mount_path = path;
    volume->allocation_unit_size = allocation_unit;
    esp_err_t result = ff_diskio_get_drive(&volume->drive);
    if (result != ESP_OK)
    {
        return result;
    }
    ff_diskio_register_sdmmc(volume->drive, &volume->card);
    volume->disk_registered = true;
    ff_sdmmc_set_disk_status_check(volume->drive, false);
    volume->drive_path[0] = (char)('0' + volume->drive);
    volume->drive_path[1] = ':';
    const esp_vfs_fat_conf_t vfs_config =
    {
        .base_path = volume->mount_path,
        .fat_drive = volume->drive_path,
        .max_files = max_files,
    };
    result = esp_vfs_fat_register(&vfs_config, &volume->filesystem);
    if (result != ESP_OK)
    {
        /* An existing registration is not ours, even if IDF returns its fs. */
        volume->filesystem = NULL;
        return result;
    }
    volume->vfs_registered = true;
    const FRESULT mount_result = _board_sd_volume_mount_fat(volume);
    if (mount_result != FR_OK)
    {
        if (recover && (mount_result == FR_NO_FILESYSTEM || mount_result == FR_INT_ERR))
        {
            return _format_and_mount(volume, true);
        }
        return ESP_FAIL;
    }
    volume->mounted = true;
    return ESP_OK;
}

esp_err_t board_sd_volume_get_space(const board_sd_volume_t *volume,
                                    uint64_t *total_bytes, uint64_t *free_bytes)
{
    if (volume == NULL || total_bytes == NULL || free_bytes == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (!volume->mounted)
    {
        return ESP_ERR_INVALID_STATE;
    }
    uint64_t total;
    uint64_t available;
    const esp_err_t result = esp_vfs_fat_info(volume->mount_path,
        &total, &available);
    if (result == ESP_OK)
    {
        *total_bytes = total;
        *free_bytes = available;
    }
    return result;
}

esp_err_t board_sd_volume_format(board_sd_volume_t *volume)
{
    if (!volume->mounted)
    {
        return ESP_ERR_INVALID_STATE;
    }
    return _format_and_mount(volume, false);
}
