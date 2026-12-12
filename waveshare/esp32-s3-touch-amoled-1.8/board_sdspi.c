#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "driver/sdspi_host.h"
#include "driver/spi_master.h"
#include "board_sd_volume.h"
#include "esp_io_expander_gpio_wrapper.h"
#include "soc/gpio_num.h"

#include "board_sdspi.h"

#define BOARD_SDSPI_DEFAULT_HOST       (SPI3_HOST)
#define BOARD_SDSPI_DEFAULT_MOSI       (GPIO_NUM_1)
#define BOARD_SDSPI_DEFAULT_MISO       (GPIO_NUM_3)
#define BOARD_SDSPI_DEFAULT_SCLK       (GPIO_NUM_2)
#define BOARD_SDSPI_DEFAULT_CS_MASK    (1U << 7)
#define BOARD_SDSPI_DEFAULT_FREQ_KHZ   (20000U)
#define BOARD_SDSPI_DEFAULT_MAX_FILES  (5)
#define BOARD_SDSPI_DEFAULT_ALLOC_UNIT (16U * 1024U)
#define BOARD_SDSPI_MAX_TRANSFER       (4096U)
#define BOARD_SDSPI_VIRTUAL_GPIO_BASE  ((uint32_t)GPIO_NUM_MAX + 7U)

struct board_sdspi
{
    board_sdspi_config_t config;
    esp_io_expander_handle_t io_expander;
    board_sd_volume_t volume;
    sdspi_dev_handle_t sdspi_handle;
    bool gpio_wrapper_registered;
    bool restore_cs;
    bool spi_bus_initialized;
    bool sdspi_initialized;
};

static board_sdspi_t *s_active_device;

static esp_err_t _board_sdspi_register_virtual_gpio(board_sdspi_t *device)
{
#if CONFIG_IO_EXPANDER_ENABLE_GPIO_API_WRAPPER
    const esp_err_t result = esp_io_expander_gpio_wrapper_append_handler(
                                 device->io_expander, BOARD_SDSPI_VIRTUAL_GPIO_BASE);
    if (result == ESP_OK)
    {
        device->gpio_wrapper_registered = true;
    }
    return result;
#else
    (void)device;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

static esp_err_t _board_sdspi_release_partial(board_sdspi_t *device)
{
    esp_err_t result = board_sd_volume_release(&device->volume);
    if (result != ESP_OK)
    {
        return result;
    }
    if (device->sdspi_initialized)
    {
        result = sdspi_host_remove_device(device->sdspi_handle);
        if (result != ESP_OK)
        {
            return result;
        }
        device->sdspi_initialized = false;
    }
    /* IDF switches CS to input while removing the SDSPI device. */
    if (device->restore_cs)
    {
        result = board_tca9554_configure_outputs(device->config.io_expander,
            device->config.cs_pin_mask, device->config.cs_pin_mask);
        if (result != ESP_OK)
        {
            return result;
        }
        device->restore_cs = false;
    }
    if (device->spi_bus_initialized)
    {
        result = spi_bus_free(device->config.host);
        if (result != ESP_OK)
        {
            return result;
        }
        device->spi_bus_initialized = false;
    }
    if (device->gpio_wrapper_registered)
    {
        result = esp_io_expander_gpio_wrapper_remove_handler(device->io_expander);
        if (result != ESP_OK)
        {
            return result;
        }
        device->gpio_wrapper_registered = false;
    }
    s_active_device = NULL;
    free(device);
    return ESP_OK;
}

void board_sdspi_config_init(board_sdspi_config_t *config)
{
    if (config == NULL)
    {
        return;
    }
    *config = (board_sdspi_config_t)
    {
        .io_expander = NULL,
        .host = BOARD_SDSPI_DEFAULT_HOST,
        .mosi_io_num = BOARD_SDSPI_DEFAULT_MOSI,
        .miso_io_num = BOARD_SDSPI_DEFAULT_MISO,
        .sclk_io_num = BOARD_SDSPI_DEFAULT_SCLK,
        .cs_pin_mask = BOARD_SDSPI_DEFAULT_CS_MASK,
        .max_freq_khz = BOARD_SDSPI_DEFAULT_FREQ_KHZ,
        .mount_path = "/sdcard",
        .format_if_mount_failed = false,
        .max_files = BOARD_SDSPI_DEFAULT_MAX_FILES,
        .allocation_unit_size = BOARD_SDSPI_DEFAULT_ALLOC_UNIT,
    };
}

esp_err_t board_sdspi_mount(const board_sdspi_config_t *config,
                            board_sdspi_t **out_device)
{
    if (config == NULL || out_device == NULL || config->io_expander == NULL ||
            config->cs_pin_mask != BOARD_SDSPI_DEFAULT_CS_MASK ||
            !board_sd_path_valid(config->mount_path) ||
            config->max_freq_khz < 400U || config->max_freq_khz > 40000U ||
            config->max_files <= 0 ||
            !board_sd_volume_allocation_unit_valid(config->allocation_unit_size))
    {
        return ESP_ERR_INVALID_ARG;
    }
    *out_device = NULL;
    if (s_active_device != NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }
    board_sdspi_t *device = calloc(1U, sizeof(*device));
    if (device == NULL)
    {
        return ESP_ERR_NO_MEM;
    }
    device->config = *config;
    device->io_expander = board_tca9554_get_sd_cs(config->io_expander);
    if (device->io_expander == NULL)
    {
        free(device);
        return ESP_ERR_INVALID_STATE;
    }
    s_active_device = device;
    device->restore_cs = true;
    esp_err_t result = board_tca9554_configure_outputs(config->io_expander,
        config->cs_pin_mask, config->cs_pin_mask);
    if (result == ESP_OK)
    {
        result = _board_sdspi_register_virtual_gpio(device);
    }
    if (result != ESP_OK)
    {
        goto cleanup;
    }
    const spi_bus_config_t bus_config =
    {
        .mosi_io_num = config->mosi_io_num,
        .miso_io_num = config->miso_io_num,
        .sclk_io_num = config->sclk_io_num,
        .quadwp_io_num = GPIO_NUM_NC,
        .quadhd_io_num = GPIO_NUM_NC,
        .max_transfer_sz = BOARD_SDSPI_MAX_TRANSFER,
    };
    result = spi_bus_initialize(config->host, &bus_config, SDSPI_DEFAULT_DMA);
    if (result != ESP_OK)
    {
        goto cleanup;
    }
    device->spi_bus_initialized = true;
    result = sdspi_host_init();
    if (result != ESP_OK)
    {
        goto cleanup;
    }
    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.host_id = config->host;
    slot_config.gpio_cs = (gpio_num_t)BOARD_SDSPI_VIRTUAL_GPIO_BASE;
    slot_config.gpio_cd = SDSPI_SLOT_NO_CD;
    slot_config.gpio_wp = SDSPI_SLOT_NO_WP;
    slot_config.gpio_int = SDSPI_SLOT_NO_INT;
    result = sdspi_host_init_device(&slot_config, &device->sdspi_handle);
    if (result != ESP_OK)
    {
        goto cleanup;
    }
    device->sdspi_initialized = true;
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = device->sdspi_handle;
    host.max_freq_khz = (int)config->max_freq_khz;
    result = sdmmc_card_init(&host, &device->volume.card);
    if (result != ESP_OK)
    {
        goto cleanup;
    }
    result = board_sd_volume_mount(&device->volume, device->config.mount_path,
                                   config->max_files, config->allocation_unit_size,
                                   config->format_if_mount_failed);
    if (result != ESP_OK)
    {
        goto cleanup;
    }
    *out_device = device;
    return ESP_OK;

cleanup:
    {
        const esp_err_t cleanup_result = _board_sdspi_release_partial(device);
        if (cleanup_result != ESP_OK)
        {
            *out_device = device;
            return cleanup_result;
        }
    }
    return result;
}

esp_err_t board_sdspi_unmount(board_sdspi_t *device)
{
    if (device == NULL)
    {
        return ESP_OK;
    }
    if (s_active_device != device)
    {
        return ESP_ERR_INVALID_STATE;
    }
    return _board_sdspi_release_partial(device);
}

bool board_sdspi_is_mounted(const board_sdspi_t *device)
{
    return device != NULL && s_active_device == device && device->volume.mounted;
}

const char *board_sdspi_get_mount_path(const board_sdspi_t *device)
{
    return board_sdspi_is_mounted(device) ? device->config.mount_path : NULL;
}

esp_err_t board_sdspi_get_space(const board_sdspi_t *device,
                                uint64_t *total_bytes, uint64_t *free_bytes)
{
    if (total_bytes == NULL || free_bytes == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (!board_sdspi_is_mounted(device))
    {
        return ESP_ERR_INVALID_STATE;
    }
    return board_sd_volume_get_space(&device->volume, total_bytes, free_bytes);
}

esp_err_t board_sdspi_format(board_sdspi_t *device)
{
    return board_sdspi_is_mounted(device) ? board_sd_volume_format(&device->volume) :
           ESP_ERR_INVALID_STATE;
}
