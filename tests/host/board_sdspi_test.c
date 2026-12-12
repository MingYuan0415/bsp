#include "board_sdmmc.h"
#include "driver/sdmmc_host.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "board_sdspi.h"
#include "driver/sdspi_host.h"
#include "esp_io_expander_gpio_wrapper.h"
#include "esp_vfs_fat.h"
#include "esp_vfs.h"
#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "soc/gpio_num.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define TEST_ERROR 0x5501

struct board_tca9554
{
    int unused;
};
static struct board_tca9554 s_tca;
static int s_expander;
static FATFS s_fs;
static sdmmc_card_t *s_card;

typedef enum stage
{
    NONE, HOST_STATE, SLOT_QUERY, HOST_DELETE, LDO_ADD, LDO_DEL, DAT3_RESET, DIRECTION, LEVEL, WRAPPER_ADD, BUS_INIT, HOST_INIT, DEVICE_INIT,
    CARD_INIT, DRIVE_ALLOC, VFS_REGISTER, FAT_MOUNT, FAT_UNMOUNT, PARTITION,
    MKFS, CAPACITY, VFS_UNREGISTER, DEVICE_REMOVE, BUS_FREE, WRAPPER_REMOVE,
} stage_t;

static struct
{
    stage_t fail;
    unsigned failures;
    unsigned calls[WRAPPER_REMOVE + 1];
    char path[ESP_VFS_PATH_MAX];
    bool foreign_vfs;
    bool controller;
    bool hosted;
    bool fail_after_remove;
    bool fail_slot_add;
    bool bus;
    bool ldo;
    bool wrapper;
    bool device;
    bool disk;
    bool vfs;
    bool raw_vfs;
    bool fat;
    bool fat_registered;
    bool zero_capacity;
    bool no_filesystem;
    bool remount_failure;
    unsigned mounts;
    unsigned formats;
    size_t allocation_unit;
} s_test;

static esp_err_t _stage(stage_t stage)
{
    ++s_test.calls[stage];
    if (s_test.fail == stage && s_test.failures != 0U)
    {
        --s_test.failures;
        return TEST_ERROR;
    }
    return ESP_OK;
}

static void _reset(void)
{
    assert(!s_test.controller && !s_test.hosted);
    assert(!s_test.ldo && !s_test.bus && !s_test.wrapper && !s_test.device &&
           !s_test.disk && !s_test.vfs && !s_test.raw_vfs && !s_test.fat_registered);
    memset(&s_test, 0, sizeof(s_test));
    s_card = NULL;
}

esp_io_expander_handle_t board_tca9554_get_sd_cs(board_tca9554_t *device)
{
    return device == &s_tca ? &s_expander : NULL;
}

esp_err_t board_tca9554_set_direction(board_tca9554_t *device,
                                      uint8_t mask, bool output)
{
    assert(device == &s_tca && mask == (1U << 7) && output);
    return _stage(DIRECTION);
}

esp_err_t board_tca9554_set_output_level(board_tca9554_t *device,
        uint8_t mask, uint8_t level)
{
    assert(device == &s_tca && mask == (1U << 7) && level == 1U);
    return _stage(LEVEL);
}

esp_err_t board_tca9554_configure_outputs(board_tca9554_t *device, uint8_t mask, uint8_t levels)
{
    assert(mask == levels);
    esp_err_t result = board_tca9554_set_output_level(device, mask, 1U);
    return result != ESP_OK ? result : board_tca9554_set_direction(device, mask, true);
}

esp_err_t esp_io_expander_gpio_wrapper_append_handler(
    esp_io_expander_handle_t handle, uint32_t base)
{
    assert(handle == &s_expander && base == GPIO_NUM_MAX + 7);
    const esp_err_t result = _stage(WRAPPER_ADD);
    s_test.wrapper = result == ESP_OK;
    return result;
}

esp_err_t esp_io_expander_gpio_wrapper_remove_handler(esp_io_expander_handle_t handle)
{
    assert(handle == &s_expander && s_test.wrapper && !s_test.bus);
    const esp_err_t result = _stage(WRAPPER_REMOVE);
    if (result == ESP_OK)
    {
        s_test.wrapper = false;
    }
    return result;
}

esp_err_t spi_bus_initialize(spi_host_device_t host, const spi_bus_config_t *config,
                             spi_dma_chan_t dma)
{
    assert(host == SPI3_HOST && s_test.wrapper && dma == SDSPI_DEFAULT_DMA);
    assert(config->mosi_io_num == GPIO_NUM_1 && config->miso_io_num == GPIO_NUM_3);
    assert(config->sclk_io_num == GPIO_NUM_2);
    const esp_err_t result = _stage(BUS_INIT);
    s_test.bus = result == ESP_OK;
    return result;
}

esp_err_t spi_bus_free(spi_host_device_t host)
{
    assert(host == SPI3_HOST && s_test.bus && !s_test.device);
    const esp_err_t result = _stage(BUS_FREE);
    if (result == ESP_OK)
    {
        s_test.bus = false;
    }
    return result;
}

esp_err_t sdspi_host_init(void)
{
    return _stage(HOST_INIT);
}

esp_err_t sdspi_host_init_device(const sdspi_device_config_t *config,
                                 sdspi_dev_handle_t *handle)
{
    assert(s_test.bus && config->host_id == SPI3_HOST);
    assert(config->gpio_cs == GPIO_NUM_MAX + 7);
    assert(config->gpio_cd == SDSPI_SLOT_NO_CD && config->gpio_wp == SDSPI_SLOT_NO_WP);
    const esp_err_t result = _stage(DEVICE_INIT);
    if (result == ESP_OK)
    {
        s_test.device = true;
        *handle = 42;
    }
    return result;
}

esp_err_t sdspi_host_remove_device(sdspi_dev_handle_t handle)
{
    assert(handle == 42 && s_test.device && !s_test.disk && !s_test.vfs && !s_test.raw_vfs);
    const esp_err_t result = _stage(DEVICE_REMOVE);
    if (result == ESP_OK)
    {
        s_test.device = false;
    }
    return result;
}

esp_err_t sdmmc_card_init(const sdmmc_host_t *host, sdmmc_card_t *card)
{
    assert(host->slot == (s_test.ldo ? 0 : 42) && host->max_freq_khz == 20000);
    assert(s_test.device);
    if (s_test.ldo)
    {
        assert(host->pwr_ctrl_handle == &s_test.ldo);
        assert(host->set_cclk_always_on(0, false) == ESP_OK);
    }
    s_card = card;
    card->host = *host;
    card->csd.sector_size = 512U;
    return _stage(CARD_INIT);
}

esp_err_t ff_diskio_get_drive(BYTE *drive)
{
    const esp_err_t result = _stage(DRIVE_ALLOC);
    if (result == ESP_OK)
    {
        *drive = 0U;
    }
    return result;
}

void ff_diskio_register_sdmmc(BYTE drive, sdmmc_card_t *card)
{
    assert(drive == 0U && card == s_card && s_test.device && !s_test.disk);
    s_test.disk = true;
}

void ff_sdmmc_set_disk_status_check(BYTE drive, bool enable)
{
    assert(drive == 0U && !enable);
}

void ff_diskio_unregister(BYTE drive)
{
    assert(drive == 0U && s_test.disk && !s_test.fat_registered &&
           !s_test.vfs && !s_test.raw_vfs);
    s_test.disk = false;
}

esp_err_t esp_vfs_fat_register(const esp_vfs_fat_conf_t *config, FATFS **fs)
{
    if (s_test.foreign_vfs)
    {
        *fs = &s_fs;
        return ESP_ERR_INVALID_STATE;
    }
    /* Match IDF 6.1's strlcpy(base_path, path, sizeof(base_path) - 1). */
    snprintf(s_test.path, sizeof(s_test.path) - 1U, "%s", config->base_path);
    assert(strcmp(config->fat_drive, "0:") == 0 && config->max_files == 5U);
    assert(s_test.disk && !s_test.vfs);
    const esp_err_t result = _stage(VFS_REGISTER);
    if (result == ESP_OK)
    {
        s_test.vfs = true;
        s_test.raw_vfs = true;
        *fs = &s_fs;
    }
    return result;
}

esp_err_t esp_vfs_fat_unregister_path(const char *path)
{
    if (strcmp(path, s_test.path) != 0)
    {
        return ESP_ERR_INVALID_STATE;
    }
    assert(s_test.vfs && s_test.raw_vfs && !s_test.fat_registered);
    s_test.vfs = false;
    s_test.raw_vfs = false;
    return _stage(VFS_UNREGISTER);
}

FRESULT f_mount(FATFS *fs, const char *drive, BYTE immediate)
{
    assert(strcmp(drive, "0:") == 0 && s_test.disk && s_test.vfs);
    if (fs == NULL)
    {
        assert(immediate == 0U);
        if (_stage(FAT_UNMOUNT) != ESP_OK)
        {
            return FR_DISK_ERR;
        }
        s_test.fat = false;
        s_test.fat_registered = false;
        return FR_OK;
    }
    assert(fs == &s_fs && immediate == 1U);
    ++s_test.mounts;
    s_test.fat_registered = true; /* FatFs retains fs even when mount fails. */
    if (_stage(FAT_MOUNT) != ESP_OK || (s_test.remount_failure && s_test.formats != 0U))
    {
        return FR_DISK_ERR;
    }
    if (s_test.no_filesystem && s_test.formats == 0U)
    {
        return FR_NO_FILESYSTEM;
    }
    s_test.fat = true;
    return FR_OK;
}

FRESULT f_fdisk(BYTE drive, const LBA_t partitions[], void *work)
{
    assert(drive == 0U && partitions[0] == 100U && work != NULL);
    assert(!s_test.fat_registered && s_test.disk);
    return _stage(PARTITION) == ESP_OK ? FR_OK : FR_DISK_ERR;
}

FRESULT f_mkfs(const char *drive, const MKFS_PARM *options, void *work, UINT size)
{
    assert(strcmp(drive, "0:") == 0 && !s_test.fat_registered);
    assert(options->fmt == FM_ANY && options->n_fat == 2U);
    assert(work != NULL && size >= 512U);
    s_test.allocation_unit = options->au_size;
    ++s_test.formats;
    return _stage(MKFS) == ESP_OK ? FR_OK : FR_DISK_ERR;
}

esp_err_t esp_vfs_fat_info(const char *path, uint64_t *total, uint64_t *available)
{
    assert(strcmp(path, s_test.path) == 0 && s_test.fat && s_test.vfs);
    const esp_err_t result = _stage(CAPACITY);
    if (result == ESP_OK)
    {
        *total = s_test.zero_capacity ? 0U : UINT64_C(16) * 1024U * 1024U * 1024U;
        *available = UINT64_C(12) * 1024U * 1024U * 1024U;
    }
    return result;
}

static board_sdspi_t *_mount(bool recover, esp_err_t *result)
{
    board_sdspi_config_t config;
    board_sdspi_config_init(&config);
    config.io_expander = &s_tca;
    config.format_if_mount_failed = recover;
    board_sdspi_t *device = NULL;
    *result = board_sdspi_mount(&config, &device);
    return device;
}

static void _test_mount_stage_failures(void)
{
    const stage_t stages[] = {DIRECTION, LEVEL, WRAPPER_ADD, BUS_INIT, HOST_INIT,
                              DEVICE_INIT, CARD_INIT, DRIVE_ALLOC, VFS_REGISTER, FAT_MOUNT
                             };
    for (size_t i = 0U; i < sizeof(stages) / sizeof(stages[0]); ++i)
    {
        _reset();
        s_test.fail = stages[i];
        s_test.failures = 1U;
        esp_err_t result;
        board_sdspi_t *device = _mount(false, &result);
        assert(result != ESP_OK && device == NULL);
        assert(s_test.formats == 0U);
        _reset();
        device = _mount(false, &result);
        assert(result == ESP_OK && board_sdspi_is_mounted(device));
        assert(board_sdspi_unmount(device) == ESP_OK);
    }
}

static void _test_cleanup_stage_retries(void)
{
    const stage_t stages[] = {FAT_UNMOUNT, VFS_UNREGISTER, DEVICE_REMOVE,
                              BUS_FREE, WRAPPER_REMOVE
                             };
    for (size_t i = 0U; i < sizeof(stages) / sizeof(stages[0]); ++i)
    {
        _reset();
        esp_err_t result;
        board_sdspi_t *device = _mount(false, &result);
        assert(result == ESP_OK);
        s_test.fail = stages[i];
        s_test.failures = 2U;
        assert(board_sdspi_unmount(device) != ESP_OK);
        assert(!board_sdspi_is_mounted(device));
        if (stages[i] != VFS_UNREGISTER)
        {
            assert(board_sdspi_unmount(device) != ESP_OK);
        }
        assert(board_sdspi_unmount(device) == ESP_OK);
        assert(s_test.calls[stages[i]] == (stages[i] == VFS_UNREGISTER ? 1U : 3U));
    }
}

static void _test_format_stages(void)
{
    const stage_t stages[] = {FAT_UNMOUNT, MKFS, FAT_MOUNT, CAPACITY};
    for (size_t i = 0U; i < sizeof(stages) / sizeof(stages[0]); ++i)
    {
        _reset();
        esp_err_t result;
        board_sdspi_t *device = _mount(false, &result);
        assert(result == ESP_OK);
        s_test.fail = stages[i];
        s_test.failures = 1U;
        assert(board_sdspi_format(device) != ESP_OK);
        assert(!board_sdspi_is_mounted(device));
        assert(board_sdspi_format(device) == ESP_ERR_INVALID_STATE);
        assert(board_sdspi_unmount(device) == ESP_OK);
    }
    _reset();
    esp_err_t result;
    board_sdspi_t *device = _mount(false, &result);
    assert(result == ESP_OK && board_sdspi_format(device) == ESP_OK);
    assert(s_test.mounts == 2U && s_test.formats == 1U);
    assert(s_test.allocation_unit == 16384U);
    s_test.zero_capacity = true;
    assert(board_sdspi_format(device) == ESP_FAIL);
    assert(!board_sdspi_is_mounted(device));
    assert(board_sdspi_unmount(device) == ESP_OK);
}

static void _test_recovery_only_and_remount_cleanup(void)
{
    _reset();
    s_test.no_filesystem = true;
    esp_err_t result;
    assert(_mount(false, &result) == NULL && result != ESP_OK);
    assert(s_test.formats == 0U);
    _reset();
    s_test.no_filesystem = true;
    board_sdspi_t *device = _mount(true, &result);
    assert(result == ESP_OK && board_sdspi_is_mounted(device));
    assert(s_test.formats == 1U && s_test.calls[PARTITION] == 1U);
    assert(board_sdspi_unmount(device) == ESP_OK);
    _reset();
    s_test.no_filesystem = true;
    s_test.remount_failure = true;
    s_test.fail = VFS_UNREGISTER;
    s_test.failures = 2U;
    device = _mount(true, &result);
    assert(result != ESP_OK && device != NULL);
    assert(!board_sdspi_is_mounted(device));
    assert(!s_test.vfs && !s_test.raw_vfs && s_test.disk);
    assert(board_sdspi_unmount(device) == ESP_OK);
    _reset();
    s_test.no_filesystem = true;
    s_test.fail = PARTITION;
    s_test.failures = 1U;
    assert(_mount(true, &result) == NULL && result != ESP_OK);
    assert(s_test.formats == 0U);
}

static void _test_configuration_and_capacity(void)
{
    _reset();
    board_sdspi_config_t config;
    board_sdspi_config_init(&config);
    config.io_expander = &s_tca;
    board_sdspi_t *device = NULL;
    assert(!config.format_if_mount_failed);
    config.allocation_unit_size = 1000U;
    assert(board_sdspi_mount(&config, &device) == ESP_ERR_INVALID_ARG);
    config.allocation_unit_size = 16384U;
    memset(config.mount_path, 'x', sizeof(config.mount_path));
    config.mount_path[0] = '/';
    assert(board_sdspi_mount(&config, &device) == ESP_ERR_INVALID_ARG);
    esp_err_t result;
    device = _mount(false, &result);
    assert(result == ESP_OK);
    assert(strcmp(board_sdspi_get_mount_path(device), "/sdcard") == 0);
    uint64_t total = 1U;
    uint64_t available = 1U;
    assert(board_sdspi_get_space(device, &total, &available) == ESP_OK);
    assert(total == UINT64_C(16) * 1024U * 1024U * 1024U);
    s_test.fail = CAPACITY;
    s_test.failures = 1U;
    total = 1U;
    available = 1U;
    assert(board_sdspi_get_space(device, &total, &available) == TEST_ERROR);
    assert(total == 1U && available == 1U);
    assert(board_sdspi_get_space(device, NULL, &available) == ESP_ERR_INVALID_ARG);
    assert(board_sdspi_unmount(device) == ESP_OK);
    assert(board_sdspi_format(NULL) == ESP_ERR_INVALID_STATE);
}

esp_err_t sd_pwr_ctrl_new_on_chip_ldo(const sd_pwr_ctrl_ldo_config_t *config, sd_pwr_ctrl_handle_t *handle)
{
    assert(!s_test.ldo && config->ldo_chan_id == 4);
    esp_err_t result = _stage(LDO_ADD);
    s_test.ldo = result == ESP_OK;
    *handle = &s_test.ldo;
    return result;
}

esp_err_t sd_pwr_ctrl_del_on_chip_ldo(sd_pwr_ctrl_handle_t handle)
{
    assert(s_test.ldo && handle == &s_test.ldo && !s_test.device);
    esp_err_t result = _stage(LDO_DEL);
    s_test.ldo = result != ESP_OK;
    return result;
}

int gpio_reset_pin(gpio_num_t pin)
{
    assert(pin == 42 && !s_test.device && s_test.ldo);
    return _stage(DAT3_RESET);
}

esp_err_t sdmmc_host_get_state(sdmmc_host_state_t *state)
{
    assert(!state->host_initialized && !state->num_of_init_slots);
    if (s_test.controller)
    {
        state->host_initialized = true;
        state->num_of_init_slots = s_test.hosted + s_test.device;
    }
    return _stage(HOST_STATE);
}

esp_err_t sdmmc_host_deinit(void)
{
    assert(s_test.controller && !s_test.hosted && !s_test.device && s_test.ldo);
    esp_err_t result = _stage(HOST_DELETE);
    s_test.controller = result != ESP_OK;
    return result;
}

esp_err_t sdmmc_host_init(void)
{
    assert(s_test.ldo);
    esp_err_t result = _stage(HOST_INIT);
    if (result == ESP_OK)
    {
        s_test.controller = true;
    }
    return result;
}

esp_err_t sdmmc_host_init_slot(int slot, const sdmmc_slot_config_t *config)
{
    assert(slot == 0 && config->width == 4 && !s_test.device);
    if (s_test.fail_slot_add)
    {
        return ESP_FAIL;
    }
    esp_err_t result = _stage(DEVICE_INIT);
    s_test.device = result == ESP_OK;
    return result;
}

esp_err_t sdmmc_host_set_cclk_always_on(int slot, bool on)
{
    assert(slot == 0 && on);
    return ESP_OK;
}

esp_err_t sdmmc_host_is_slot_set_to_uhs1(int slot, bool *is_uhs1)
{
    assert(slot == 0 && is_uhs1 && s_test.controller && s_test.ldo);
    esp_err_t result = _stage(SLOT_QUERY);
    if (result != ESP_OK)
    {
        return result;
    }
    *is_uhs1 = false;
    return s_test.device ? ESP_OK : ESP_ERR_INVALID_ARG;
}

esp_err_t sdmmc_host_deinit_slot(int slot)
{
    assert(slot == 0 && s_test.device && !s_test.disk && !s_test.vfs);
    esp_err_t result = _stage(DEVICE_REMOVE);
    if (result == ESP_OK)
    {
        s_test.device = false;
        if (s_test.fail_after_remove)
        {
            return TEST_ERROR;
        }
        s_test.controller = s_test.hosted;
    }
    return result;
}

static void _test_sdmmc(void)
{
    board_sdmmc_config_t config;
    board_sdmmc_config_init(&config);
    board_sdmmc_t *device = NULL;
    const stage_t stages[] = {LDO_ADD, HOST_INIT, DEVICE_INIT, CARD_INIT, DRIVE_ALLOC,
                              VFS_REGISTER, FAT_MOUNT, FAT_UNMOUNT, VFS_UNREGISTER, DEVICE_REMOVE, DAT3_RESET, LDO_DEL
                             };
    for (size_t i = 0; i < sizeof(stages) / sizeof(stages[0]); i++)
    {
        _reset();
        s_test.fail = stages[i];
        s_test.failures = 1;
        esp_err_t result = board_sdmmc_mount(&config, &device);
        if (i < 7U)
        {
            assert(result != ESP_OK && device == NULL && s_test.formats == 0);
            continue;
        }
        assert(result == ESP_OK && board_sdmmc_is_mounted(device));
        assert(board_sdmmc_unmount(device) != ESP_OK);
        assert(!board_sdmmc_is_mounted(device));
        assert(board_sdmmc_unmount(device) == ESP_OK);
    }
    for (int i = 0; i < 3; ++i)
    {
        _reset();
        assert(board_sdmmc_mount(&config, &device) == ESP_OK);
        s_test.remount_failure = i == 0;
        s_test.zero_capacity = i == 1;
        assert((board_sdmmc_format(device) == ESP_OK) == (i == 2));
        assert(board_sdmmc_is_mounted(device) == (i == 2));
        assert(board_sdmmc_unmount(device) == ESP_OK);
    }
    _reset();
    s_test.no_filesystem = true;
    s_test.fail = LDO_DEL;
    s_test.failures = 1;
    assert(board_sdmmc_mount(&config, &device) == TEST_ERROR && device != NULL);
    assert(!board_sdmmc_is_mounted(device) && board_sdmmc_unmount(device) == ESP_OK);
}

static void _test_shared_controller(void)
{
    _reset();
    board_sdmmc_config_t config;
    board_sdmmc_config_init(&config);
    board_sdmmc_t *device = NULL;
    s_test.fail = HOST_STATE;
    s_test.failures = 1;
    assert(board_sdmmc_mount(&config, &device) == TEST_ERROR);
    assert(s_test.calls[LDO_ADD] == 0);
    _reset();
    s_test.fail_slot_add = true;
    s_test.fail = HOST_DELETE;
    s_test.failures = 1;
    assert(board_sdmmc_mount(&config, &device) == TEST_ERROR && device != NULL);
    assert(s_test.controller && s_test.ldo && !s_test.device);
    assert(!board_sdmmc_get_mount_path(device));
    assert(board_sdmmc_unmount(device) == ESP_OK);
    assert(s_test.calls[HOST_DELETE] == 2 && s_test.calls[DAT3_RESET] == 0);
    _reset();
    s_test.fail_slot_add = true;
    s_test.fail = HOST_DELETE;
    s_test.failures = 1;
    assert(board_sdmmc_mount(&config, &device) == TEST_ERROR && device != NULL);
    /* Slot 1 acquired the host before cleanup was retried. */
    s_test.hosted = true;
    assert(board_sdmmc_unmount(device) == ESP_OK);
    assert(s_test.controller && s_test.calls[HOST_DELETE] == 1);
    s_test.controller = s_test.hosted = false;
    for (int hosted = 0; hosted <= 1; ++hosted)
    {
        for (int outcome = 0; outcome < 3; ++outcome)
        {
            _reset();
            s_test.controller = true;
            s_test.hosted = hosted;
            s_test.fail = DEVICE_INIT;
            s_test.failures = 1;
            assert(board_sdmmc_mount(&config, &device) == TEST_ERROR && device == NULL);
            assert(s_test.controller && s_test.calls[HOST_DELETE] == 0);
            assert(board_sdmmc_mount(&config, &device) == ESP_OK);
            if (outcome != 0)
            {
                s_test.fail_after_remove = outcome == 2;
                s_test.fail = DEVICE_REMOVE;
                s_test.failures = outcome == 1;
                assert(board_sdmmc_unmount(device) == TEST_ERROR);
                assert(board_sdmmc_get_mount_path(device) == NULL);
                assert(s_test.calls[DAT3_RESET] == 0);
                s_test.fail = HOST_STATE;
                s_test.failures = 1;
                assert(board_sdmmc_unmount(device) == TEST_ERROR);
                assert(s_test.ldo && s_test.calls[DEVICE_REMOVE] == 1);
            }
            assert(board_sdmmc_unmount(device) == ESP_OK);
            assert(s_test.calls[DEVICE_REMOVE] == (outcome == 1 ? 2U : 1U));
            assert(s_test.calls[HOST_DELETE] == 0 && s_test.hosted == hosted);
            assert(s_test.controller == (hosted || outcome == 2));
            s_test.controller = s_test.hosted = false;
        }
    }
    _reset();
    assert(board_sdmmc_mount(&config, &device) == ESP_OK);
    s_test.fail_after_remove = true;
    s_test.fail = HOST_DELETE;
    s_test.failures = 1;
    assert(board_sdmmc_unmount(device) == TEST_ERROR);
    assert(board_sdmmc_unmount(device) == TEST_ERROR);
    assert(s_test.controller && s_test.ldo && !s_test.device);
    assert(board_sdmmc_unmount(device) == ESP_OK);
    assert(s_test.calls[DEVICE_REMOVE] == 1 && s_test.calls[HOST_DELETE] == 2);
    _reset();
}

static void _test_hosted_changes_between_retries(void)
{
    board_sdmmc_config_t config;
    board_sdmmc_config_init(&config);
    board_sdmmc_t *device = NULL;
    _reset();
    s_test.controller = s_test.hosted = true;
    assert(board_sdmmc_mount(&config, &device) == ESP_OK);
    s_test.fail = DEVICE_REMOVE;
    s_test.failures = 1;
    assert(board_sdmmc_unmount(device) == TEST_ERROR && s_test.device);
    /* A lower slot count can mean Hosted left while slot 0 is still ours. */
    s_test.hosted = false;
    s_test.fail = SLOT_QUERY;
    s_test.failures = 1;
    assert(board_sdmmc_unmount(device) == TEST_ERROR);
    assert(s_test.ldo && s_test.device && !s_test.calls[DAT3_RESET]);
    assert(board_sdmmc_unmount(device) == ESP_OK);
    assert(s_test.calls[DEVICE_REMOVE] == 2 && !s_test.controller && !s_test.ldo);

    _reset();
    assert(board_sdmmc_mount(&config, &device) == ESP_OK);
    s_test.fail_after_remove = true;
    assert(board_sdmmc_unmount(device) == TEST_ERROR && !s_test.device);
    /* The count is unchanged when Hosted takes over the empty controller. */
    s_test.hosted = true;
    assert(board_sdmmc_unmount(device) == ESP_OK);
    assert(s_test.controller && s_test.hosted && !s_test.ldo);
    assert(s_test.calls[DEVICE_REMOVE] == 1 && !s_test.calls[HOST_DELETE]);
    s_test.controller = s_test.hosted = false;
    _reset();
}

static void _test_paths(void)
{
    _reset();
    board_sdspi_config_t spi;
    board_sdspi_config_init(&spi);
    spi.io_expander = &s_tca;
    board_sdmmc_config_t mmc;
    board_sdmmc_config_init(&mmc);
    board_sdspi_t *a = NULL;
    board_sdmmc_t *b = NULL;
    uint64_t total, available;
    assert(board_sdspi_get_space(a, &total, &available) == ESP_ERR_INVALID_STATE);
    assert(board_sdmmc_get_space(b, &total, &available) == ESP_ERR_INVALID_STATE);
    assert(board_sdspi_get_space(a, NULL, &available) == ESP_ERR_INVALID_ARG);
    assert(board_sdmmc_get_space(b, NULL, &available) == ESP_ERR_INVALID_ARG);
    assert(board_sdspi_unmount(NULL) == ESP_OK && board_sdmmc_unmount(NULL) == ESP_OK);
    const char *bad[] = {"", "/", "sd", "/sd/", "/1234567890123", "/12345678901234", "/123456789012345"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]) + 2; ++i)
    {
        memset(spi.mount_path, 'x', sizeof(spi.mount_path));
        spi.mount_path[0] = '/';
        if (i < sizeof(bad) / sizeof(bad[0]))
        {
            strcpy(spi.mount_path, bad[i]);
        }
        else if (i == sizeof(bad) / sizeof(bad[0]))
        {
            spi.mount_path[sizeof(spi.mount_path) - 1U] = 0;
        }
        memcpy(mmc.mount_path, spi.mount_path, sizeof(mmc.mount_path));
        assert(board_sdspi_mount(&spi, &a) == ESP_ERR_INVALID_ARG);
        assert(board_sdmmc_mount(&mmc, &b) == ESP_ERR_INVALID_ARG);
    }
    for (size_t i = 0; i <= WRAPPER_REMOVE; ++i)
    {
        assert(s_test.calls[i] == 0);
    }
    strcpy(spi.mount_path, "/123456789012");
    strcpy(mmc.mount_path, spi.mount_path);
    s_test.foreign_vfs = true;
    assert(board_sdspi_mount(&spi, &a) == ESP_ERR_INVALID_STATE && !a);
    assert(board_sdmmc_mount(&mmc, &b) == ESP_ERR_INVALID_STATE && !b);
    assert(!s_test.calls[VFS_UNREGISTER] && !s_test.calls[FAT_MOUNT]);
    s_test.foreign_vfs = false;
    for (unsigned i = 0; i < 1000; ++i)
    {
        assert(board_sdspi_mount(&spi, &a) == ESP_OK);
        assert(board_sdspi_get_space(a, &total, &available) == ESP_OK);
        assert(board_sdspi_unmount(a) == ESP_OK);
        assert(board_sdmmc_mount(&mmc, &b) == ESP_OK);
        assert(board_sdmmc_get_space(b, &total, &available) == ESP_OK);
        assert(board_sdmmc_unmount(b) == ESP_OK);
    }
    assert(s_test.calls[VFS_UNREGISTER] == 2000);
    _reset();
}

int main(void)
{
    _test_paths();
    _test_shared_controller();
    _test_hosted_changes_between_retries();
    _test_sdmmc();
    _test_mount_stage_failures();
    _test_cleanup_stage_retries();
    _test_format_stages();
    _test_recovery_only_and_remount_cleanup();
    _test_configuration_and_capacity();
    _reset();
    puts("board SDSPI ownership regression passed");
    return 0;
}
