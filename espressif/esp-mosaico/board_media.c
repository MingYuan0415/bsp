#define DBG_TAG "mosaico_media"
#include "mt_log.h"

#include "board_media.h"
#include "board_nand_volume.h"
#include "esp_blockdev/generic_partition.h"
#include "esp_nand_blockdev.h"
#include "nand.h"
#include "esp_vfs_fat.h"
#include "diskio_impl.h"
#include "diskio_bdl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <fcntl.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>

#define MEDIA_PATH "/media"
#define MEDIA_FORMAT_WORK_BYTES 4096U

typedef struct media_refresh
{
    struct media_refresh *next;
    uint32_t page;
    uint8_t data[];
} media_refresh_t;

/* sd_storage_service serializes lifecycle changes and drains all file
 * leases before a destructive request or release reaches this backend. */
typedef struct board_media
{
    esp_blockdev_handle_t physical;
    esp_blockdev_handle_t logical;
    esp_blockdev_handle_t volume;
    media_refresh_t *refresh;
    BYTE drive;
    char drive_path[3];
    FATFS *filesystem;
    bool disk_registered;
    bool fat_attached;
    bool mounted;
    int max_files;
    size_t allocation_unit;
} board_media_t;

static board_media_t s_media;

static bool _media_available(void)
{
    return true;
}

static bool _media_mounted(void)
{
    return s_media.mounted;
}

static const char *_media_path(void)
{
    return s_media.mounted ? MEDIA_PATH : NULL;
}

static esp_err_t _media_space(uint64_t *total, uint64_t *available)
{
    if (!total || !available)
    {
        return ESP_ERR_INVALID_ARG;
    }
    return s_media.mounted ? esp_vfs_fat_info(MEDIA_PATH, total, available) :
           ESP_ERR_INVALID_STATE;
}

static esp_err_t _media_sync(void)
{
    return s_media.logical ? s_media.logical->ops->sync(s_media.logical) :
           ESP_ERR_INVALID_STATE;
}

esp_err_t board_media_deinit(void)
{
    if (s_media.mounted)
    {
        esp_err_t result = _media_sync();
        if (result != ESP_OK)
        {
            return result;
        }
        s_media.mounted = false;
    }
    if (s_media.fat_attached)
    {
        if (f_mount(NULL, s_media.drive_path, 0) != FR_OK)
        {
            return ESP_FAIL;
        }
        s_media.fat_attached = false;
    }
    if (s_media.filesystem)
    {
        esp_err_t result = esp_vfs_fat_unregister_path(MEDIA_PATH);
        s_media.filesystem = NULL;
        if (result != ESP_OK)
        {
            return result;
        }
    }
    if (s_media.disk_registered)
    {
        ff_diskio_unregister(s_media.drive);
        ff_diskio_clear_pdrv_bdl(s_media.volume);
        s_media.disk_registered = false;
    }
    if (s_media.volume)
    {
        esp_err_t result = s_media.volume->ops->release(s_media.volume);
        s_media.volume = NULL;
        if (result != ESP_OK)
        {
            return result;
        }
    }
    if (s_media.physical)
    {
        /* The wear-leveling handle owns its physical parent, while the
         * generic partition above does not own the wear-leveling handle. */
        esp_blockdev_handle_t device = s_media.logical ? s_media.logical : s_media.physical;
        esp_err_t result = device->ops->release(device);
        s_media.logical = NULL;
        s_media.physical = NULL;
        if (result != ESP_OK)
        {
            return result;
        }
    }
    return board_nand_close();
}

static esp_err_t _media_open_device(void)
{
    esp_err_t result = board_nand_open(&s_media.physical);
    if (result == ESP_OK)
    {
        if (s_media.physical->device_flags.read_only)
        {
            return ESP_ERR_NOT_SUPPORTED;
        }
        LOG_I("SPI NAND: %llu MiB, page %u, erase block %u",
              (unsigned long long)(s_media.physical->geometry.disk_size >> 20),
              (unsigned)s_media.physical->geometry.read_size,
              (unsigned)s_media.physical->geometry.erase_size);
    }
    return result;
}

static esp_err_t _media_erase(void)
{
    esp_blockdev_handle_t raw = s_media.physical;
    const size_t size = raw->geometry.erase_size;
    if (!size || !raw->geometry.disk_size || raw->geometry.disk_size % size)
    {
        return ESP_ERR_INVALID_SIZE;
    }
    esp_err_t result = board_nand_set_pending(true);
    if (result != ESP_OK)
    {
        return result;
    }
    uint32_t skipped = 0;
    for (uint64_t offset = 0; offset < raw->geometry.disk_size; offset += size)
    {
        esp_blockdev_cmd_arg_is_bad_block_t block = {.num = (uint32_t)(offset / size)};
        result = raw->ops->ioctl(raw, ESP_BLOCKDEV_CMD_IS_BAD_BLOCK, &block);
        if (result != ESP_OK)
        {
            return result;
        }
        if (block.status)
        {
            ++skipped;
            continue;
        }
        result = raw->ops->erase(raw, offset, size);
        if (result != ESP_OK)
        {
            return result;
        }
        if ((block.num & 3U) == 0U)
        {
            vTaskDelay(1);
        }
    }
    LOG_I("erase complete, skipped %lu bad blocks", (unsigned long)skipped);
    return ESP_OK;
}

static esp_err_t _media_register_fat(const bsp_media_config_t *cfg, uint32_t pages)
{
    esp_blockdev_handle_t dev = s_media.logical;
    const size_t page = dev->geometry.read_size;
    esp_err_t result = esp_blockdev_generic_partition_get(dev, page, (uint64_t)pages * page,
        &s_media.volume);
    if (result == ESP_OK)
    {
        result = ff_diskio_get_drive(&s_media.drive);
    }
    if (result == ESP_OK)
    {
        result = ff_diskio_register_bdl(s_media.drive, s_media.volume);
    }
    if (result != ESP_OK)
    {
        return result;
    }
    s_media.disk_registered = true;
    s_media.drive_path[0] = '0' + s_media.drive;
    s_media.drive_path[1] = ':';
    s_media.drive_path[2] = 0;
    const esp_vfs_fat_conf_t conf =
    {
        .base_path = MEDIA_PATH,
        .fat_drive = s_media.drive_path,
        .max_files = cfg->max_files,
    };
    return esp_vfs_fat_register(&conf, &s_media.filesystem);
}

static esp_err_t _media_verify_new_filesystem(void)
{
    static const char text[] = "MicroTech";
    const char *path = MEDIA_PATH "/.volume-test";
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
    {
        return ESP_FAIL;
    }
    bool ok = write(fd, text, sizeof(text)) == sizeof(text);
    if (close(fd) != 0 || !ok || _media_sync() != ESP_OK)
    {
        return ESP_FAIL;
    }
    fd = open(path, O_RDONLY, 0);
    if (fd < 0)
    {
        return ESP_FAIL;
    }
    char buffer[sizeof(text)];
    ok = read(fd, buffer, sizeof(buffer)) == sizeof(buffer) &&
         memcmp(buffer, text, sizeof(text)) == 0;
    if (close(fd) != 0 || !ok || unlink(path) != 0)
    {
        return ESP_FAIL;
    }
    return _media_sync();
}

static esp_err_t _media_check_volume(const bsp_media_config_t *cfg, bool initialize,
                                     uint8_t *work, uint64_t *total, uint64_t *available)
{
    esp_blockdev_handle_t dev = s_media.logical;
    const size_t page = dev->geometry.read_size;
    if ((page != 2048U && page != 4096U) || dev->geometry.write_size != page ||
            dev->geometry.disk_size / page < BOARD_NAND_MIN_PAGES + 2U)
    {
        return ESP_ERR_INVALID_SIZE;
    }
    /* Leave a small margin for bad-block growth. The header, not the current
     * Dhara estimate, fixes the filesystem length across subsequent boots. */
    uint32_t pages = (uint32_t)((dev->geometry.disk_size / page - 1U) * 98U / 100U);
    if (!initialize)
    {
        esp_err_t result = dev->ops->read(dev, work, page, 0, page);
        if (result != ESP_OK)
        {
            return result;
        }
        pages = board_nand_header_decode(work, page, dev->geometry.disk_size);
        if (!pages)
        {
            LOG_W("no committed MicroTech volume, NAND left untouched");
            return ESP_ERR_NOT_FOUND;
        }
    }
    esp_err_t result = _media_register_fat(cfg, pages);
    if (result != ESP_OK)
    {
        return result;
    }
    if (initialize)
    {
        const MKFS_PARM format =
        {
            .fmt = FM_ANY | FM_SFD,
            .n_fat = 2,
            .au_size = cfg->allocation_unit_size,
        };
        if (f_mkfs(s_media.drive_path, &format, work, MEDIA_FORMAT_WORK_BYTES) != FR_OK)
        {
            return ESP_FAIL;
        }
    }
    /* f_mount attaches a pointer even on probe failure. */
    s_media.fat_attached = true;
    if (f_mount(s_media.filesystem, s_media.drive_path, 1) != FR_OK)
    {
        return ESP_FAIL;
    }
    result = esp_vfs_fat_info(MEDIA_PATH, total, available);
    if (result != ESP_OK || *total == 0 || *total > (uint64_t)pages * page || *available > *total)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }
    if (initialize)
    {
        result = _media_verify_new_filesystem();
        if (result != ESP_OK)
        {
            return result;
        }
        memset(work, 0xff, page);
        board_nand_header_encode(work, page, pages);
        result = dev->ops->write(dev, work, 0, page);
        if (result != ESP_OK || _media_sync() != ESP_OK)
        {
            return ESP_FAIL;
        }
        memset(work, 0, page);
        result = dev->ops->read(dev, work, page, 0, page);
        if (result != ESP_OK || board_nand_header_decode(work, page, dev->geometry.disk_size) != pages)
        {
            return ESP_ERR_INVALID_RESPONSE;
        }
        result = board_nand_set_pending(false);
        if (result != ESP_OK)
        {
            return result;
        }
    }
    return ESP_OK;
}

/* spi_nand_flash 1.5.1 calls the FTL write callback from read_page after
 * correcting ECC. Keep the corrected bytes until the whole volume passes
 * the read-only probe, including the header, FAT and capacity checks. */
static esp_err_t _media_defer_refresh(spi_nand_flash_device_t *nand, const uint8_t *data,
                                      uint32_t page)
{
    if (!nand_ecc_exceeds_data_refresh_threshold(&nand->chip.ecc_data))
    {
        return ESP_ERR_NOT_SUPPORTED;
    }
    media_refresh_t *refresh = malloc(sizeof(*refresh) + nand->chip.page_size);
    if (!refresh)
    {
        return ESP_ERR_NO_MEM;
    }
    refresh->page = page;
    memcpy(refresh->data, data, nand->chip.page_size);
    refresh->next = s_media.refresh;
    s_media.refresh = refresh;
    return ESP_OK;
}

static esp_err_t _media_mount_volume(const bsp_media_config_t *cfg, bool initialize,
                                     uint8_t *work)
{
    uint64_t total = 0;
    uint64_t available = 0;
    spi_nand_flash_device_t *nand = s_media.physical->ctx;
    const spi_nand_ops *ops = nand->ops;
    spi_nand_ops probe = *ops;
    if (!initialize)
    {
        probe.write = _media_defer_refresh;
        nand->ops = &probe;
    }
    esp_err_t err = _media_check_volume(cfg, initialize, work, &total, &available);
    nand->ops = ops;
    if (err != ESP_OK)
    {
        goto exit;
    }
    s_media.physical->device_flags.read_only = false;
    for (media_refresh_t *item = s_media.refresh; item; item = item->next)
    {
        err = spi_nand_flash_write_page(nand, item->data, item->page);
        if (err != ESP_OK)
        {
            goto exit;
        }
    }
    if (s_media.refresh)
    {
        err = _media_sync();
        if (err != ESP_OK)
        {
            goto exit;
        }
    }
    s_media.max_files = cfg->max_files;
    s_media.allocation_unit = cfg->allocation_unit_size;
    s_media.mounted = true;
    LOG_I("MicroTech volume %s: %llu / %llu bytes free", MEDIA_PATH,
          (unsigned long long)available, (unsigned long long)total);

exit:
    while (s_media.refresh)
    {
        media_refresh_t *item = s_media.refresh;
        s_media.refresh = item->next;
        free(item);
    }
    return err;
}

static esp_err_t _media_open(const bsp_media_config_t *cfg, bool initialize)
{
    if (!cfg || !cfg->mount_point || strcmp(cfg->mount_point, MEDIA_PATH) != 0 ||
            cfg->max_files <= 0)
    {
        return ESP_ERR_INVALID_ARG;
    }
    esp_err_t result = board_media_deinit();
    if (result == ESP_OK && !initialize)
    {
        result = board_nand_check_pending();
    }
    if (result == ESP_OK)
    {
        result = _media_open_device();
    }
    if (result == ESP_OK)
    {
        s_media.physical->device_flags.read_only = !initialize;
        if (initialize)
        {
            result = _media_erase();
        }
    }
    if (result == ESP_OK)
    {
        result = spi_nand_flash_wl_get_blockdev(s_media.physical, &s_media.logical);
    }
    if (result == ESP_OK)
    {
        uint8_t *work = malloc(MEDIA_FORMAT_WORK_BYTES);
        result = work ? _media_mount_volume(cfg, initialize, work) : ESP_ERR_NO_MEM;
        free(work);
    }
    /* The service retains the handle on error and performs unwind/retry. */
    return result;
}

static esp_err_t _media_mount(const bsp_media_config_t *cfg)
{
    if (s_media.mounted)
    {
        return cfg && cfg->mount_point && strcmp(cfg->mount_point, MEDIA_PATH) == 0 &&
               cfg->allocation_unit_size == s_media.allocation_unit &&
               cfg->max_files == s_media.max_files ? ESP_OK : ESP_ERR_INVALID_STATE;
    }
    return _media_open(cfg, cfg && cfg->format_if_mount_failed);
}

static esp_err_t _media_format(const bsp_media_config_t *cfg)
{
    return s_media.mounted ? _media_open(cfg, true) : ESP_ERR_INVALID_STATE;
}

esp_err_t board_media_init(void)
{
    const bsp_media_ops_t ops =
    {
        .is_available = _media_available,
        .mount = _media_mount,
        .unmount = board_media_deinit,
        .is_mounted = _media_mounted,
        .get_mount_point = _media_path,
        .format = _media_format,
        .get_space = _media_space,
        .sync = _media_sync,
    };
    return bsp_hal_register_media(&ops);
}
