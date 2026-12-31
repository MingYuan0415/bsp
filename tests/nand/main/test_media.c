#include "board_media.h"
#include "board_nand_volume.h"
#include "esp_nand_blockdev.h"
#include "esp_vfs.h"
#include "nand.h"
#include "nand_linux_mmap_emul.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

/* Model 128 MiB of user pages, plus the emulator's 64 spare bytes per page.
 * Keep both areas across Linux NAND emulator recreations. */
#define PAGE_BYTES 2048U
#define BLOCK_BYTES (64U * (PAGE_BYTES + 64U))
static uint8_t s_image[1024U * BLOCK_BYTES];
static bsp_media_ops_t s_media;
static esp_blockdev_ops_t s_hooks;
static const esp_blockdev_ops_t *s_raw;
static unsigned s_opens;
static size_t s_writes;
static size_t s_erases;
static bool s_pending;
static bool s_fail_guard;
static bool s_fail_commit;
static bool s_fail_erase;
static uint32_t s_refresh_pages;
static bool s_fail_sync;

esp_err_t __real_spi_nand_flash_read_page(spi_nand_flash_device_t *dev, uint8_t *data,
        uint32_t page);

/* The Linux backend leaves ECC status untouched. Inject the same status as
 * the chip so the driver applies its own refresh threshold and write path. */
esp_err_t __wrap_spi_nand_flash_read_page(spi_nand_flash_device_t *dev, uint8_t *data,
        uint32_t page)
{
    uint32_t bit = page < 32U ? 1U << page : 0;
    if (s_refresh_pages & bit)
    {
        s_refresh_pages &= ~bit;
        dev->chip.ecc_data.ecc_corrected_bits_status = NAND_ECC_1_TO_4_BITS_CORRECTED;
    }
    esp_err_t result = __real_spi_nand_flash_read_page(dev, data, page);
    dev->chip.ecc_data.ecc_corrected_bits_status = NAND_ECC_OK;
    return result;
}

esp_err_t __real_spi_nand_flash_sync(spi_nand_flash_device_t *dev);

esp_err_t __wrap_spi_nand_flash_sync(spi_nand_flash_device_t *dev)
{
    if (s_fail_sync)
    {
        s_fail_sync = false;
        return ESP_FAIL;
    }
    return __real_spi_nand_flash_sync(dev);
}

int nand_host_close(int fd)
{
    return syscall(SYS_close, fd);
}

int nand_host_ftruncate(int fd, off_t length)
{
    return syscall(SYS_ftruncate, fd, length);
}

static esp_err_t _capture(esp_blockdev_handle_t device)
{
    nand_emul_get_stats(device->ctx, NULL, &s_writes, &s_erases, NULL, NULL);
    ESP_ERROR_CHECK(nand_emul_read(device->ctx, 0, s_image, sizeof(s_image)));
    return s_raw->release(device);
}

static esp_err_t _erase(esp_blockdev_handle_t dev, uint64_t offset, size_t length)
{
    if (s_fail_erase && offset >= dev->geometry.erase_size)
    {
        return ESP_FAIL;
    }
    return s_raw->erase(dev, offset, length);
}

esp_err_t board_nand_open(esp_blockdev_handle_t *device)
{
    static nand_file_mmap_emul_config_t emul = {.flash_file_size = sizeof(s_image)};
    spi_nand_flash_config_t cfg = {.emul_conf = &emul, .gc_factor = 45};
    ESP_ERROR_CHECK(nand_flash_get_blockdev(&cfg, device));
    ESP_ERROR_CHECK(nand_emul_write((*device)->ctx, 0, s_image, sizeof(s_image)));
    nand_emul_clear_stats((*device)->ctx);
    s_raw = (*device)->ops;
    s_hooks = *s_raw;
    s_hooks.release = _capture;
    s_hooks.erase = _erase;
    (*device)->ops = &s_hooks;
    ++s_opens;
    return ESP_OK;
}

esp_err_t board_nand_close(void)
{
    return ESP_OK;
}

esp_err_t board_nand_check_pending(void)
{
    return s_pending ? ESP_ERR_NOT_FOUND : ESP_OK;
}

esp_err_t board_nand_set_pending(bool value)
{
    if (value ? s_fail_guard : s_fail_commit)
    {
        return ESP_FAIL;
    }
    s_pending = value;
    return ESP_OK;
}

esp_err_t bsp_hal_register_media(const bsp_media_ops_t *ops)
{
    s_media = *ops;
    return ESP_OK;
}

static void _write_logical_page(uint32_t page, const uint8_t *data)
{
    esp_blockdev_handle_t raw;
    esp_blockdev_handle_t logical;
    ESP_ERROR_CHECK(board_nand_open(&raw));
    ESP_ERROR_CHECK(spi_nand_flash_wl_get_blockdev(raw, &logical));
    assert(logical->geometry.write_size == PAGE_BYTES);
    ESP_ERROR_CHECK(logical->ops->write(logical, data, page * PAGE_BYTES, PAGE_BYTES));
    ESP_ERROR_CHECK(logical->ops->sync(logical));
    ESP_ERROR_CHECK(logical->ops->release(logical));
}

static void _round_trip(bool save)
{
    const char *path = "/media/照片与录音.bin";
    int fd = open(path, save ? O_CREAT | O_WRONLY | O_EXCL : O_RDONLY, 0600);
    assert(fd >= 0);
    uint8_t bytes[521];
    for (unsigned n = 0; n < 85U; ++n)
    {
        if (save)
        {
            memset(bytes, n, sizeof(bytes));
            assert(write(fd, bytes, sizeof(bytes)) == sizeof(bytes));
        }
        else
        {
            assert(read(fd, bytes, sizeof(bytes)) == sizeof(bytes));
            for (size_t i = 0; i < sizeof(bytes); ++i)
            {
                assert(bytes[i] == n);
            }
        }
    }
    assert(close(fd) == 0);
}

/* The recorder streams 16 kHz stereo 16-bit samples. Simulate its file
 * length, final header rewrite and rename using deterministic test bytes. */
static void _long_file(const bsp_media_config_t *cfg)
{
    /* glibc fopen and variable-size __read_chk bypass the Linux target's
     * VFS syscall wrappers. Send variable-length reads to IDF directly. */
    static const char *part = "/media/recording.part";
    static const char *file = "/media/recording.bin";
    static uint32_t data[8192];
    struct _reent context = {0};
    const uint32_t length = 30U * 60U * 16000U * 2U * sizeof(int16_t);
    uint32_t header[11] = {0};
    uint64_t total, before;
    ESP_ERROR_CHECK(s_media.get_space(&total, &before));
    assert(before >= length + sizeof(header));
    for (uint32_t take = 0; take < 2; ++take)
    {
        int out = open(part, O_CREAT | O_EXCL | O_RDWR, 0600);
        assert(out >= 0 && write(out, header, sizeof(header)) == sizeof(header));
        for (uint32_t offset = 0; offset < length; offset += sizeof(data))
        {
            size_t size = length - offset < sizeof(data) ? length - offset : sizeof(data);
            for (unsigned i = 0; i < size / sizeof(*data); ++i)
            {
                data[i] = take + offset + i;
            }
            assert(write(out, data, size) == (ssize_t)size);
        }
        struct stat st;
        assert(lseek(out, 0, SEEK_CUR) == length + sizeof(header));
        header[10] = length;
        assert(lseek(out, 0, SEEK_SET) == 0);
        assert(write(out, header, sizeof(header)) == sizeof(header));
        assert(fsync(out) == 0 && close(out) == 0 && rename(part, file) == 0);
        ESP_ERROR_CHECK(s_media.sync());
        ESP_ERROR_CHECK(s_media.unmount());
        ESP_ERROR_CHECK(s_media.mount(cfg));
        int in = open(file, O_RDONLY, 0);
        assert(in >= 0 && fstat(in, &st) == 0 && st.st_size == length + sizeof(header));
        memset(header, 0, sizeof(header));
        assert(read(in, header, sizeof(header)) == sizeof(header));
        assert(header[10] == length);
        header[10] = 0;
        for (uint32_t offset = 0; offset < length; offset += sizeof(data))
        {
            size_t size = length - offset < sizeof(data) ? length - offset : sizeof(data);
            assert(esp_vfs_read(&context, in, data, size) == (ssize_t)size);
            for (unsigned i = 0; i < size / sizeof(*data); ++i)
            {
                assert(data[i] == take + offset + i);
            }
        }
        assert(read(in, data, 1) == 0);
        assert(close(in) == 0 && unlink(file) == 0);
        uint64_t after;
        ESP_ERROR_CHECK(s_media.get_space(&total, &after));
        assert(after == before);
        _round_trip(false);
    }
}

static void _record_until_full(const bsp_media_config_t *cfg)
{
    static const char *part = "/media/recording.part";
    static const char *file = "/media/recording.bin";
    static uint8_t chunk[32768];
    for (size_t i = 0; i < sizeof(chunk); ++i)
    {
        chunk[i] = (uint8_t)(i * 37U + 11U);
    }
    uint64_t total, before;
    ESP_ERROR_CHECK(s_media.get_space(&total, &before));
    uint32_t header[11] = {0};
    int out = open(part, O_CREAT | O_EXCL | O_RDWR, 0600);
    assert(out >= 0 && write(out, header, sizeof(header)) == sizeof(header));
    uint64_t pcm_bytes = 0;
    ssize_t written;
    do
    {
        errno = 0;
        written = write(out, chunk, sizeof(chunk));
        if (written > 0)
        {
            pcm_bytes += (uint64_t)written;
        }
    }
    while (written == sizeof(chunk) && pcm_bytes < before);

    /* The 44-byte header forces one positive short write before ENOSPC. */
    assert(written > 0 && (size_t)written < sizeof(chunk));
    assert(pcm_bytes != 0 && pcm_bytes % 4U == 0);
    assert(pcm_bytes + sizeof(header) == before);
    errno = 0;
    assert(write(out, chunk, sizeof(chunk)) == -1 && errno == ENOSPC);
    uint64_t available;
    ESP_ERROR_CHECK(s_media.get_space(&total, &available));
    assert(available == 0);
    struct stat st;
    assert(fstat(out, &st) == 0 && st.st_size == (off_t)before);
    header[10] = (uint32_t)pcm_bytes;
    assert(lseek(out, 0, SEEK_SET) == 0);
    assert(write(out, header, sizeof(header)) == sizeof(header));
    assert(fsync(out) == 0 && close(out) == 0 && rename(part, file) == 0);
    ESP_ERROR_CHECK(s_media.sync());
    ESP_ERROR_CHECK(s_media.unmount());
    ESP_ERROR_CHECK(s_media.mount(cfg));
    int in = open(file, O_RDONLY, 0);
    assert(in >= 0 && fstat(in, &st) == 0 && st.st_size == (off_t)(pcm_bytes + sizeof(header)));
    memset(header, 0, sizeof(header));
    assert(read(in, header, sizeof(header)) == sizeof(header) && header[10] == pcm_bytes);
    uint8_t tail[16];
    const off_t offset = st.st_size - (off_t)sizeof(tail);
    assert(lseek(in, offset, SEEK_SET) == offset);
    assert(read(in, tail, sizeof(tail)) == sizeof(tail));
    assert((size_t)written >= sizeof(tail));
    assert(memcmp(tail, chunk + written - sizeof(tail), sizeof(tail)) == 0);
    assert(close(in) == 0 && unlink(file) == 0);
    uint64_t after;
    ESP_ERROR_CHECK(s_media.get_space(&total, &after));
    assert(after == before);
    _round_trip(false);
}

void app_main(void)
{
    bsp_media_config_t normal =
    {
        .mount_point = "/media", .max_files = 5, .allocation_unit_size = 16384,
    };
    bsp_media_config_t recover = normal;
    recover.format_if_mount_failed = true;
    ESP_ERROR_CHECK(board_media_init());
    memset(s_image, 0xff, sizeof(s_image));
    memcpy(s_image, "factory", 7);
    memset(s_image + 4 * BLOCK_BYTES + PAGE_BYTES, 0, 2);
    assert(s_media.mount(&normal) == ESP_ERR_NOT_FOUND);
    assert(!s_media.is_mounted());
    ESP_ERROR_CHECK(s_media.unmount());
    assert(s_erases == 0 && s_writes == 0 && !memcmp(s_image, "factory", 7));
    assert(s_media.format(&normal) == ESP_ERR_INVALID_STATE);

    s_fail_guard = true;
    assert(s_media.mount(&recover) == ESP_FAIL);
    ESP_ERROR_CHECK(s_media.unmount());
    assert(s_erases == 0 && s_writes == 0 && !s_pending);
    s_fail_guard = false;

    ESP_ERROR_CHECK(s_media.mount(&recover));
    assert(!s_pending && s_media.is_mounted());
    assert(!strcmp(s_media.get_mount_point(), "/media"));
    uint64_t total, available;
    ESP_ERROR_CHECK(s_media.get_space(&total, &available));
    assert(total > 64U * 1024U * 1024U && total == available && total < 128U * 1024U * 1024U);
    _round_trip(true);
    ESP_ERROR_CHECK(s_media.sync());
    ESP_ERROR_CHECK(s_media.unmount());
    assert(s_image[4 * BLOCK_BYTES + PAGE_BYTES] == 0);
    /* A failed checkpoint must fail the mount itself, before unmount can sync. */
    s_refresh_pages = 1U << 8;
    s_fail_sync = true;
    assert(s_media.mount(&normal) == ESP_FAIL && !s_media.is_mounted());
    assert(!s_refresh_pages && !s_fail_sync);
    ESP_ERROR_CHECK(s_media.unmount());

    /* MicroTech header, FAT boot sector and a FAT entry page. */
    s_refresh_pages = (1U << 0) | (1U << 1) | (1U << 8);
    ESP_ERROR_CHECK(s_media.mount(&normal));
    assert(!s_refresh_pages);
    _round_trip(false);
    ESP_ERROR_CHECK(s_media.unmount());
    assert(s_writes > 0);
    ESP_ERROR_CHECK(s_media.mount(&normal));
    _round_trip(false);
    ESP_ERROR_CHECK(s_media.get_space(&total, &available));
    assert(available < total);
    _long_file(&normal);
    _record_until_full(&normal);

    s_fail_erase = true;
    assert(s_media.format(&normal) == ESP_FAIL);
    assert(s_pending && !s_media.is_mounted());
    ESP_ERROR_CHECK(s_media.unmount());
    unsigned count = s_opens;
    assert(s_media.mount(&normal) == ESP_ERR_NOT_FOUND && count == s_opens);
    s_fail_erase = false;
    s_fail_commit = true;
    assert(s_media.mount(&recover) == ESP_FAIL);
    ESP_ERROR_CHECK(s_media.unmount());
    assert(s_pending);
    count = s_opens;
    assert(s_media.mount(&normal) == ESP_ERR_NOT_FOUND && count == s_opens);
    s_fail_commit = false;
    ESP_ERROR_CHECK(s_media.mount(&recover));
    ESP_ERROR_CHECK(s_media.format(&normal));
    ESP_ERROR_CHECK(s_media.unmount());
    ESP_ERROR_CHECK(s_media.mount(&normal));
    ESP_ERROR_CHECK(s_media.get_space(&total, &available));
    assert(total == available);
    ESP_ERROR_CHECK(s_media.unmount());
    assert(s_erases == 0 && s_writes == 0);

    /* A missing marker with intact FAT and a valid marker with a damaged FAT
     * boot sector both leave the NAND untouched, including during teardown. */
    static const uint8_t zero[PAGE_BYTES];
    _write_logical_page(0, zero);
    s_refresh_pages = 1U;
    assert(s_media.mount(&normal) == ESP_ERR_NOT_FOUND && !s_media.is_mounted());
    assert(!s_refresh_pages);
    ESP_ERROR_CHECK(s_media.unmount());
    assert(s_erases == 0 && s_writes == 0);
    ESP_ERROR_CHECK(s_media.mount(&recover));
    ESP_ERROR_CHECK(s_media.unmount());
    /* A valid header bounding a larger FAT passes f_mount but fails the
     * capacity check after the FAT scan. Discard all pending refreshes. */
    static uint8_t header[PAGE_BYTES];
    board_nand_header_encode(header, PAGE_BYTES, BOARD_NAND_MIN_PAGES);
    _write_logical_page(0, header);
    s_refresh_pages = 1U << 8;
    assert(s_media.mount(&normal) == ESP_ERR_INVALID_RESPONSE && !s_media.is_mounted());
    assert(!s_refresh_pages);
    ESP_ERROR_CHECK(s_media.unmount());
    assert(s_erases == 0 && s_writes == 0);
    _write_logical_page(1, zero);
    s_refresh_pages = 1U << 1;
    assert(s_media.mount(&normal) == ESP_FAIL && !s_media.is_mounted());
    assert(!s_refresh_pages);
    ESP_ERROR_CHECK(s_media.unmount());
    assert(s_erases == 0 && s_writes == 0);
    puts("PASS 128 MiB Mosaico NAND, ECC refresh, sync failure, interrupted erase, recovery, UTF-8 file, "
         "two 30-minute streams, ENOSPC recording recovery, remount and damaged FAT");
    exit(0);
}
