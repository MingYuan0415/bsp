/**
 * @brief  ESP32-P4 board SD card on SDMMC slot 0
 * @note   The card uses the slot-0 IOMUX pins (CLK 43, CMD 44, D0-D3 39-42)
 *         and the on-chip LDO4 which supplies the SDMMC IO rail. The C6 hosted
 *         SDIO lives on slot 1, so the two devices do not share pins. No card
 *         detect pin exists, so mounting is explicit.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "board_sd_volume.h"
#include "sd_pwr_ctrl.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "sdmmc_cmd.h"

#include "board_sdmmc.h"

#define BOARD_SDMMC_DEFAULT_MOUNT      "/sdcard"
#define BOARD_SDMMC_DEFAULT_MAX_FILES  (5)
#define BOARD_SDMMC_DEFAULT_ALLOC_UNIT (16U * 1024U)
#define BOARD_SDMMC_DEFAULT_FREQ_KHZ   (20000U)
#define BOARD_SDMMC_SLOT               (0)
#define BOARD_SDMMC_LDO_CHAN           (4)
#define BOARD_SDMMC_WIDTH              (4)

typedef enum board_sdmmc_slot_state
{
    BOARD_SDMMC_SLOT_FREE,
    BOARD_SDMMC_SLOT_OWNED,
    BOARD_SDMMC_SLOT_UNCERTAIN,
} board_sdmmc_slot_state_t;

struct board_sdmmc
{
    board_sd_volume_t volume;
    sd_pwr_ctrl_handle_t pwr_ctrl;
    char mount_path[64];
    board_sdmmc_slot_state_t slot_state;
    bool created_host;
    bool dat3_owned;
};

static board_sdmmc_t *s_active;

/*
 * P4 rev v1.3 can lose the card clock between commands when the SDHOST
 * low-power gate is enabled. Keep CCLK on for the whole mounted lifetime;
 * this also keeps the ACMD41 window stable on cards that are slow to enter
 * the idle state.
 */
static esp_err_t _board_sdmmc_keep_clock_on(int slot, bool always_on)
{
    (void)always_on;
    return sdmmc_host_set_cclk_always_on(slot, true);
}

void board_sdmmc_config_init(board_sdmmc_config_t *config)
{
    if (config == NULL)
    {
        return;
    }
    *config = (board_sdmmc_config_t)
    {
        .mount_path = BOARD_SDMMC_DEFAULT_MOUNT,
        .format_if_mount_failed = false,
        .max_files = BOARD_SDMMC_DEFAULT_MAX_FILES,
        .allocation_unit_size = BOARD_SDMMC_DEFAULT_ALLOC_UNIT,
        .max_freq_khz = BOARD_SDMMC_DEFAULT_FREQ_KHZ,
    };
}

/* IDF may consume slot 0 before controller deletion fails. Hosted can join
 * or leave between attempts, so a nonempty controller needs a slot query. */
static esp_err_t _board_sdmmc_reconcile_slot(board_sdmmc_t *device,
        const sdmmc_host_state_t *state)
{
    if (!state->host_initialized || state->num_of_init_slots == 0)
    {
        device->slot_state = BOARD_SDMMC_SLOT_FREE;
        return ESP_OK;
    }

    /* IDF 6.1 forwards this read-only query to sd_host_slot_get_info().
     * With a fixed valid index and output, INVALID_ARG means the handle was
     * cleared. The mode itself is immaterial. Keep ownership on other errors. */
    bool uhs1 = false;
    const esp_err_t result = sdmmc_host_is_slot_set_to_uhs1(BOARD_SDMMC_SLOT, &uhs1);
    if (result == ESP_ERR_INVALID_ARG)
    {
        device->slot_state = BOARD_SDMMC_SLOT_FREE;
        return ESP_OK;
    }
    if (result == ESP_OK)
    {
        device->slot_state = BOARD_SDMMC_SLOT_OWNED;
    }
    return result;
}

static esp_err_t _board_sdmmc_release_host(board_sdmmc_t *device)
{
    if (device->slot_state == BOARD_SDMMC_SLOT_FREE && !device->created_host)
    {
        return ESP_OK;
    }
    sdmmc_host_state_t state = {0};
    esp_err_t result = ESP_OK;
    if (device->slot_state != BOARD_SDMMC_SLOT_OWNED)
    {
        result = sdmmc_host_get_state(&state);
        if (result != ESP_OK)
        {
            return result;
        }
        if (device->slot_state == BOARD_SDMMC_SLOT_UNCERTAIN)
        {
            result = _board_sdmmc_reconcile_slot(device, &state);
            if (result != ESP_OK)
            {
                return result;
            }
        }
    }
    if (device->slot_state == BOARD_SDMMC_SLOT_OWNED)
    {
        result = sdmmc_host_deinit_slot(BOARD_SDMMC_SLOT);
        if (result != ESP_OK)
        {
            device->slot_state = BOARD_SDMMC_SLOT_UNCERTAIN;
            return result;
        }
        /* IDF deletes the last slot's controller automatically. */
        device->slot_state = BOARD_SDMMC_SLOT_FREE;
        device->created_host = false;
        return ESP_OK;
    }
    if (device->created_host && state.host_initialized && state.num_of_init_slots == 0)
    {
        result = sdmmc_host_deinit();
        if (result != ESP_OK)
        {
            return result;
        }
    }
    device->created_host = false;
    return ESP_OK;
}

static esp_err_t _board_sdmmc_release(board_sdmmc_t *device)
{
    esp_err_t result = board_sd_volume_release(&device->volume);
    if (result != ESP_OK)
    {
        return result;
    }
    result = _board_sdmmc_release_host(device);
    if (result != ESP_OK)
    {
        return result;
    }
    /* IDF 6.1 drives DAT3 high via gpio_config during card identification.
     * Removing the slot disables output but retains the GPIO reservation. */
    if (device->dat3_owned)
    {
        result = gpio_reset_pin(GPIO_NUM_42);
        if (result != ESP_OK)
        {
            return result;
        }
        device->dat3_owned = false;
    }
    result = sd_pwr_ctrl_del_on_chip_ldo(device->pwr_ctrl);
    if (result != ESP_OK)
    {
        return result;
    }
    s_active = NULL;
    free(device);
    return ESP_OK;
}

esp_err_t board_sdmmc_mount(const board_sdmmc_config_t *config,
                            board_sdmmc_t **out_device)
{
    if (config == NULL || out_device == NULL || !board_sd_path_valid(config->mount_path) ||
            (config->max_freq_khz != 0U && config->max_freq_khz < 400U) ||
            config->max_freq_khz > 40000U ||
            !board_sd_volume_allocation_unit_valid(config->allocation_unit_size))
    {
        return ESP_ERR_INVALID_ARG;
    }
    *out_device = NULL;
    if (s_active != NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    /* get_state leaves the output untouched when no host exists. */
    sdmmc_host_state_t initial = {0};
    esp_err_t result = sdmmc_host_get_state(&initial);
    if (result != ESP_OK)
    {
        return result;
    }
    board_sdmmc_t *device = calloc(1U, sizeof(*device));
    if (device == NULL)
    {
        return ESP_ERR_NO_MEM;
    }
    (void)snprintf(device->mount_path, sizeof(device->mount_path), "%s",
                   config->mount_path);

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = BOARD_SDMMC_SLOT;
    host.set_cclk_always_on = _board_sdmmc_keep_clock_on;
    host.max_freq_khz = config->max_freq_khz != 0U ?
                        config->max_freq_khz :
                        BOARD_SDMMC_DEFAULT_FREQ_KHZ;

    const sd_pwr_ctrl_ldo_config_t ldo_config =
    {
        .ldo_chan_id = BOARD_SDMMC_LDO_CHAN,
    };
    result = sd_pwr_ctrl_new_on_chip_ldo(&ldo_config,
                                         &device->pwr_ctrl);
    if (result != ESP_OK)
    {
        free(device);
        return result;
    }
    host.pwr_ctrl_handle = device->pwr_ctrl;

    /* Slot 0 is wired to the dedicated IOMUX pins; leaving the pin fields
     * unset selects those fixed pins instead of the GPIO matrix. */
    const sdmmc_slot_config_t slot_config =
    {
        .cd = SDMMC_SLOT_NO_CD,
        .wp = SDMMC_SLOT_NO_WP,
        .width = BOARD_SDMMC_WIDTH,
        .flags = 0,
    };

    s_active = device;
    result = sdmmc_host_init();
    if (result == ESP_OK)
    {
        device->created_host = !initial.host_initialized;
        result = sdmmc_host_init_slot(BOARD_SDMMC_SLOT, &slot_config);
    }
    if (result == ESP_OK)
    {
        device->slot_state = BOARD_SDMMC_SLOT_OWNED;
        device->dat3_owned = true;
        result = sdmmc_card_init(&host, &device->volume.card);
    }
    if (result == ESP_OK)
    {
        result = board_sd_volume_mount(&device->volume, device->mount_path,
                                       config->max_files > 0 ? config->max_files : BOARD_SDMMC_DEFAULT_MAX_FILES,
                                       config->allocation_unit_size, config->format_if_mount_failed);
    }
    if (result != ESP_OK)
    {
        const esp_err_t cleanup = _board_sdmmc_release(device);
        if (cleanup != ESP_OK)
        {
            *out_device = device;
            return cleanup;
        }
        return result;
    }
    *out_device = device;
    return ESP_OK;
}

esp_err_t board_sdmmc_unmount(board_sdmmc_t *device)
{
    if (device == NULL)
    {
        return ESP_OK;
    }
    if (device != s_active)
    {
        return ESP_ERR_INVALID_STATE;
    }
    return _board_sdmmc_release(device);
}

bool board_sdmmc_is_mounted(const board_sdmmc_t *device)
{
    return device != NULL && device == s_active && device->volume.mounted;
}

const char *board_sdmmc_get_mount_path(const board_sdmmc_t *device)
{
    return board_sdmmc_is_mounted(device) ? device->mount_path : NULL;
}

esp_err_t board_sdmmc_format(board_sdmmc_t *device)
{
    if (!board_sdmmc_is_mounted(device))
    {
        return ESP_ERR_INVALID_STATE;
    }
    return board_sd_volume_format(&device->volume);
}

esp_err_t board_sdmmc_get_space(board_sdmmc_t *device, uint64_t *total_bytes,
                                uint64_t *free_bytes)
{
    if (total_bytes == NULL || free_bytes == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (!board_sdmmc_is_mounted(device))
    {
        return ESP_ERR_INVALID_STATE;
    }
    return board_sd_volume_get_space(&device->volume, total_bytes, free_bytes);
}
