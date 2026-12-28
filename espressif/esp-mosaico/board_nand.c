#include "board_media.h"
#include "driver/spi_master.h"
#include "esp_nand_blockdev.h"
#include "nvs.h"

#define MEDIA_HOST SPI2_HOST

static bool s_bus;
static spi_device_handle_t s_spi;

esp_err_t board_nand_close(void)
{
    if (s_spi)
    {
        esp_err_t result = spi_bus_remove_device(s_spi);
        if (result != ESP_OK)
        {
            return result;
        }
        s_spi = NULL;
    }
    if (s_bus)
    {
        esp_err_t result = spi_bus_free(MEDIA_HOST);
        if (result != ESP_OK)
        {
            return result;
        }
        s_bus = false;
    }
    return ESP_OK;
}

esp_err_t board_nand_open(esp_blockdev_handle_t *device)
{
    const spi_bus_config_t bus =
    {
        .sclk_io_num = GPIO_NUM_20,
        .mosi_io_num = GPIO_NUM_21,
        .miso_io_num = GPIO_NUM_22,
        .quadhd_io_num = GPIO_NUM_24,
        .quadwp_io_num = GPIO_NUM_25,
        .data_io_default_level = true,
        .max_transfer_sz = 4096,
    };
    esp_err_t result = spi_bus_initialize(MEDIA_HOST, &bus, SPI_DMA_CH_AUTO);
    if (result != ESP_OK)
    {
        return result;
    }
    s_bus = true;
    const spi_device_interface_config_t spi =
    {
        .command_bits = 8,
        .clock_speed_hz = 20000000,
        .spics_io_num = GPIO_NUM_23,
        .queue_size = 4,
        .flags = SPI_DEVICE_HALFDUPLEX,
    };
    result = spi_bus_add_device(MEDIA_HOST, &spi, &s_spi);
    if (result != ESP_OK)
    {
        return result;
    }
    spi_nand_flash_config_t cfg =
    {
        .device_handle = s_spi,
        .gc_factor = 45,
        .io_mode = SPI_NAND_IO_MODE_QIO,
        .flags = SPI_DEVICE_HALFDUPLEX,
    };
    return nand_flash_get_blockdev(&cfg, device);
}

/* Keep a fail-closed guard outside the erase area. An interrupted erase
 * may otherwise expose an older, still valid Dhara checkpoint on reboot. */
esp_err_t board_nand_check_pending(void)
{
    nvs_handle_t handle;
    esp_err_t result = nvs_open("mt_media", NVS_READONLY, &handle);
    uint8_t pending = 0;
    if (result == ESP_OK)
    {
        result = nvs_get_u8(handle, "initializing", &pending);
        nvs_close(handle);
    }
    if (result == ESP_ERR_NVS_NOT_FOUND)
    {
        return ESP_OK;
    }
    return result == ESP_OK && pending ? ESP_ERR_NOT_FOUND : result;
}

esp_err_t board_nand_set_pending(bool pending)
{
    nvs_handle_t handle;
    esp_err_t result = nvs_open("mt_media", NVS_READWRITE, &handle);
    if (result == ESP_OK)
    {
        result = nvs_set_u8(handle, "initializing", pending ? 1U : 0U);
        if (result == ESP_OK)
        {
            result = nvs_commit(handle);
        }
        nvs_close(handle);
    }
    return result;
}
