#define DBG_TAG "mosaico_gauge"
#include "mt_log.h"

#include "board_gauge.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

/* TI SLUUBD4A, standard commands and BatteryStatus (sections 2.6-2.8, 2.21).
 * Read words directly so a failed transfer never becomes a valid zero. */
#define BQ_ADDRESS 0x55U
#define BQ_VOLTAGE 0x08U
#define BQ_BATTERY_STATUS 0x0aU
#define BQ_CURRENT 0x0cU
#define BQ_FULL_MAH 0x12U
#define BQ_STATE_OF_CHARGE 0x2cU
#define BQ_OPERATION_STATUS 0x3aU
#define BQ_DESIGN_MAH 0x3cU
#define BQ_DSG (1U << 0)
#define BQ_BATTPRES (1U << 3)
#define BQ_FC (1U << 9)
#define BQ_TIMEOUT_MS 50

#define BQ_MAC 0x3eU
#define BQ_MAC_SUM 0x60U
#define BQ_MAC_DATA_BYTES 32U
#define BQ_DEVICE_NUMBER 0x0001U
#define BQ_DEVICE_ID 0x0220U
#define BQ_GAUGING_STATUS 0x0056U
#define BQ_GAUGING_DSG (1U << 6)
#define BQ_MAC_WAIT_MS 4U

/* SLUUBD4A sections 2.2, 2.27 and 6.1. Only the working RAM is changed. */
#define BQ_SEC_MASK 0x0006U
#define BQ_SEC_FULL 0x0002U
#define BQ_SEC_UNSEALED 0x0004U
#define BQ_SEC_SEALED 0x0006U
#define BQ_INITCOMP (1U << 5)
#define BQ_CFGUPDATE (1U << 10)
#define BQ_SEAL 0x0030U
#define BQ_ENTER_CFG 0x0090U
#define BQ_EXIT_REINIT 0x0091U
#define BQ_EXIT_CFG 0x0092U
#define BQ_STATUS_POLL_MS 500U
#define BQ_SETTLE_MS 10U
#define BQ_DM_TAPER 0x9201U
#define BQ_DM_CURRENT_THRESHOLDS 0x9228U
#define BQ_DM_NEAR_FULL 0x926bU
#define BQ_DM_PROFILE 0x929aU
#define BQ_DM_CONFIG 0x929bU
#define BQ_DM_FIXED_EDV 0x92b4U
#define BQ_FACTORY_MAH 3000U
#define BQ_INTERIM_MAH 80U
#define BQ_INITIAL_FCC_MAH 75U
#define BQ_NEAR_FULL_MAH 6U
/* Fixed EDV, independent charger, synchronize RM at termination and limit FCC learning. */
#define BQ_CEDV_CONFIG 0x0d33U
#define BQ_BE16(value) ((value) >> 8), ((value) & 0xffU)

static i2c_master_dev_handle_t s_gauge;
static bool s_waiting_for_fcc;

esp_err_t board_gauge_init(i2c_master_bus_handle_t bus)
{
    if (s_gauge != NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t result = i2c_master_probe(bus, BQ_ADDRESS, BQ_TIMEOUT_MS);
    if (result != ESP_OK)
    {
        return result;
    }
    const i2c_device_config_t config =
    {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = BQ_ADDRESS,
        .scl_speed_hz = 400000,
    };
    return i2c_master_bus_add_device(bus, &config, &s_gauge);
}

esp_err_t board_gauge_deinit(void)
{
    if (!s_gauge)
    {
        return ESP_OK;
    }
    esp_err_t result = i2c_master_bus_rm_device(s_gauge);
    if (result == ESP_OK)
    {
        s_gauge = NULL;
        s_waiting_for_fcc = false;
    }
    return result;
}

static esp_err_t _gauge_word(uint8_t command, uint16_t *value)
{
    uint8_t data[2];
    esp_err_t result = i2c_master_transmit_receive(s_gauge, &command, 1,
        data, sizeof(data), BQ_TIMEOUT_MS);
    if (result == ESP_OK)
    {
        *value = (uint16_t)data[0] | (uint16_t)data[1] << 8;
    }
    return result;
}

esp_err_t board_gauge_read_metric(bsp_gauge_metric_t metric, int32_t *value)
{
    /* SLUUBD4A, Table 2-1. A signed -1 is real data for both averages. */
    static const uint8_t commands[BSP_GAUGE_COUNT] =
    {
        [BSP_GAUGE_REMAINING_MAH] = 0x10,
        [BSP_GAUGE_FULL_MAH] = BQ_FULL_MAH,
        [BSP_GAUGE_AVERAGE_MA] = 0x14,
        [BSP_GAUGE_EMPTY_MIN] = 0x16,
        [BSP_GAUGE_FULL_MIN] = 0x18,
        [BSP_GAUGE_AVERAGE_MW] = 0x24,
        [BSP_GAUGE_INTERNAL_DECIC] = 0x28,
        [BSP_GAUGE_CYCLES] = 0x2a,
        [BSP_GAUGE_HEALTH_PERCENT] = 0x2e,
        [BSP_GAUGE_DESIGN_MAH] = BQ_DESIGN_MAH,
    };
    if ((unsigned)metric >= BSP_GAUGE_COUNT || !value)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_gauge)
    {
        return ESP_ERR_NOT_FOUND;
    }
    uint16_t word;
    const esp_err_t result = _gauge_word(commands[metric], &word);
    if (result != ESP_OK)
    {
        return result;
    }
    /* If the new design word appeared before the first FCC update, withhold
     * a match until a later gauge pass confirms the initial capacity. */
    if (s_waiting_for_fcc)
    {
        if (metric == BSP_GAUGE_FULL_MAH && word == BQ_INITIAL_FCC_MAH)
        {
            s_waiting_for_fcc = false;
        }
        else if (metric == BSP_GAUGE_DESIGN_MAH && word == BOARD_GAUGE_DESIGN_MAH)
        {
            return ESP_ERR_INVALID_RESPONSE;
        }
    }
    int32_t reading = word;
    switch (metric)
    {
    case BSP_GAUGE_AVERAGE_MA:
    case BSP_GAUGE_AVERAGE_MW:
        reading = (int16_t)word;
        break;
    case BSP_GAUGE_INTERNAL_DECIC:
        if (word < 2232 || word > 4231)
        {
            return ESP_ERR_INVALID_RESPONSE;
        }
        reading = word - (word >= 2732 ? 2731 : 2732);
        break;
    case BSP_GAUGE_CYCLES:
        break;
    default:
        if (word == UINT16_MAX || (metric == BSP_GAUGE_HEALTH_PERCENT && word > 100) ||
                (!word && (metric == BSP_GAUGE_FULL_MAH || metric == BSP_GAUGE_DESIGN_MAH)))
        {
            return ESP_ERR_INVALID_RESPONSE;
        }
        break;
    }
    *value = reading;
    return ESP_OK;
}

static uint8_t _gauge_checksum(const uint8_t *data, size_t size)
{
    uint8_t sum = 0;
    for (size_t i = 0; i < size; ++i)
    {
        sum += data[i];
    }
    return UINT8_MAX - sum;
}

/* 0x3e..0x61 holds a little-endian echo, up to 32 data bytes, checksum and
 * length. A word reply includes only two data bytes in its checksum. */
static esp_err_t _gauge_mac_read(uint16_t command, uint8_t *data, size_t size)
{
    const uint8_t request[] = {BQ_MAC, (uint8_t)command, command >> 8};
    esp_err_t result = i2c_master_transmit(s_gauge, request, sizeof(request), BQ_TIMEOUT_MS);
    if (result != ESP_OK)
    {
        return result;
    }
    const bool block = size == BQ_MAC_DATA_BYTES;
    vTaskDelay(pdMS_TO_TICKS(block ? BQ_SETTLE_MS : BQ_MAC_WAIT_MS) + 1);
    if (block)
    {
        /* Reading past the echo while the gauge is still loading RAM can
         * advance it to the next block. Check the address first. */
        uint16_t echo;
        result = _gauge_word(BQ_MAC, &echo);
        if (result != ESP_OK || echo != command)
        {
            LOG_W("BQ27220 RAM address 0x%04x unavailable", command);
            return result != ESP_OK ? result : ESP_ERR_INVALID_RESPONSE;
        }
        vTaskDelay(1);
    }
    uint8_t reply[BQ_MAC_DATA_BYTES + 4];
    result = i2c_master_transmit_receive(s_gauge, request, 1, reply, sizeof(reply), BQ_TIMEOUT_MS);
    if (result != ESP_OK)
    {
        return result;
    }
    if (reply[0] != request[1] || reply[1] != request[2] || reply[35] != size + 4 ||
            reply[34] != _gauge_checksum(reply, size + 2))
    {
        if (block)
        {
            LOG_W("BQ27220 bad RAM reply for 0x%04x, echo=0x%02x%02x len=%u",
                  command, reply[1], reply[0], reply[35]);
        }
        return ESP_ERR_INVALID_RESPONSE;
    }
    memcpy(data, reply + 2, size);
    return ESP_OK;
}

static esp_err_t _gauge_control(uint16_t command)
{
    const uint8_t request[] = {0x00, (uint8_t)command, command >> 8};
    const esp_err_t err = i2c_master_transmit(s_gauge, request, sizeof(request), BQ_TIMEOUT_MS);
    vTaskDelay(pdMS_TO_TICKS(BQ_SETTLE_MS) + 1);
    return err;
}

static esp_err_t _gauge_wait_status(uint16_t mask, uint16_t expected, uint16_t *status)
{
    /* A busy gauge can briefly return all zeroes. Never treat that as a
     * successful exit. Allow up to three seconds for reinitialization. */
    for (unsigned attempt = 0; attempt <= 6; ++attempt)
    {
        if (attempt)
        {
            vTaskDelay(pdMS_TO_TICKS(BQ_STATUS_POLL_MS) + 1);
        }
        const esp_err_t err = _gauge_word(BQ_OPERATION_STATUS, status);
        if (err != ESP_OK)
        {
            return err;
        }
        if ((*status & BQ_SEC_MASK) && *status != UINT16_MAX && (*status & mask) == expected)
        {
            return ESP_OK;
        }
    }
    LOG_W("BQ27220 status timeout (0x%04x, mask=0x%04x expected=0x%04x)", *status, mask, expected);
    return ESP_ERR_TIMEOUT;
}

/* Stock BQ27220 control sequence from SLUUBD4A section 6.1. Only request
 * a transition from the preceding state and check it before proceeding. */
static esp_err_t _gauge_access(uint16_t *status, uint16_t target)
{
    if ((*status & BQ_SEC_MASK) == target)
    {
        return ESP_OK;
    }
    const bool full = target == BQ_SEC_FULL;
    if ((*status & BQ_SEC_MASK) != (full ? BQ_SEC_UNSEALED : BQ_SEC_SEALED))
    {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = _gauge_control(full ? 0xffffU : 0x0414U);
    if (err == ESP_OK)
    {
        err = _gauge_control(full ? 0xffffU : 0x3672U);
    }
    return err == ESP_OK ? _gauge_wait_status(BQ_SEC_MASK, target, status) : err;
}

/* A bus timeout may follow an accepted command. Check the state before a
 * single retry so a transient failure cannot strand the gauge in setup. */
static esp_err_t _gauge_finish_command(uint16_t command, uint16_t mask,
                                       uint16_t expected, uint16_t *status)
{
    esp_err_t err = _gauge_control(command);
    if (err == ESP_OK)
    {
        err = _gauge_wait_status(mask, expected, status);
    }
    if (err == ESP_OK)
    {
        return ESP_OK;
    }
    vTaskDelay(pdMS_TO_TICKS(BQ_STATUS_POLL_MS) + 1);
    if (_gauge_word(BQ_OPERATION_STATUS, status) != ESP_OK || !(*status & BQ_SEC_MASK) ||
            *status == UINT16_MAX)
    {
        return err;
    }
    if ((*status & mask) == expected)
    {
        return ESP_OK;
    }
    if (command == BQ_SEAL || (*status & BQ_CFGUPDATE))
    {
        err = _gauge_control(command);
        if (err != ESP_OK)
        {
            return err;
        }
    }
    return _gauge_wait_status(mask, expected, status);
}

static esp_err_t _gauge_exit_update(bool reinit, uint16_t *status)
{
    return _gauge_finish_command(reinit ? BQ_EXIT_REINIT : BQ_EXIT_CFG,
                                 BQ_CFGUPDATE | BQ_INITCOMP, BQ_INITCOMP, status);
}

static esp_err_t _gauge_seal(uint16_t *status)
{
    return _gauge_finish_command(BQ_SEAL, BQ_SEC_MASK | BQ_CFGUPDATE, BQ_SEC_SEALED, status);
}

static uint16_t _gauge_be16(const uint8_t *data)
{
    return (uint16_t)data[0] << 8 | data[1];
}

/* FCC_LIMIT caps learning at design capacity, below the initial FCC. */
static bool _gauge_valid_fcc(uint16_t full)
{
    return full > 0 && full <= BQ_INITIAL_FCC_MAH;
}

/* Early firmware changed only the capacities and learning window. Both the
 * TI and Espressif interim configurations can therefore report 65 mAh. */
static esp_err_t _gauge_check_profile(uint16_t design, bool *program)
{
    uint8_t block[BQ_MAC_DATA_BYTES];
    esp_err_t err = _gauge_mac_read(BQ_DM_PROFILE, block, sizeof(block));
    if (err != ESP_OK)
    {
        return err;
    }
    const uint16_t config = _gauge_be16(block + 1);
    uint16_t full = _gauge_be16(block + 3);
    const bool board = design == BOARD_GAUGE_DESIGN_MAH;
    const bool factory = config == 0x102aU && (design == BQ_FACTORY_MAH || board);
    const bool interim = config == 0x0d11U && (design == BQ_INTERIM_MAH || board);
    const bool current = config == BQ_CEDV_CONFIG && board;
    if (block[0] != 0 || _gauge_be16(block + 5) != design || !(factory || interim || current))
    {
        LOG_W("BQ27220 unknown profile id=%u config=0x%04x design=%u", block[0], config,
              _gauge_be16(block + 5));
        return ESP_ERR_NOT_SUPPORTED;
    }
    err = _gauge_mac_read(BQ_DM_NEAR_FULL, block, sizeof(block));
    if (err != ESP_OK)
    {
        return err;
    }
    const uint16_t near_full = _gauge_be16(block);
    /* A reset before the final commit can leave a newer window in place. */
    const bool old_window = (design == BQ_FACTORY_MAH && near_full == 200) ||
                            (!current && near_full == 5);
    if (_gauge_be16(block + 2) || (!old_window && near_full != BQ_NEAR_FULL_MAH))
    {
        LOG_W("BQ27220 unknown window=%u reserve=%u", near_full, _gauge_be16(block + 2));
        return ESP_ERR_NOT_SUPPORTED;
    }
    /* RAM can be correct before the live FCC used to compute SOC catches
     * up. Give CEDV time to refresh before deciding to reinitialize. */
    if (current && _gauge_valid_fcc(full))
    {
        for (unsigned attempt = 0; attempt < 4; ++attempt)
        {
            if (attempt)
            {
                vTaskDelay(pdMS_TO_TICKS(BQ_STATUS_POLL_MS) + 1);
            }
            err = _gauge_word(BQ_FULL_MAH, &full);
            if (err != ESP_OK || full == UINT16_MAX)
            {
                return err == ESP_OK ? ESP_ERR_INVALID_RESPONSE : err;
            }
            if (_gauge_valid_fcc(full))
            {
                break;
            }
        }
    }
    *program = !current || !_gauge_valid_fcc(full);
    LOG_I("BQ27220 config=0x%04x design=%umAh FCC=%umAh %s", config, design, full,
          *program ? "updating" : "retained");
    return ESP_OK;
}

/* Stage big-endian RAM words, commit just those bytes with MACDataSum and
 * MACDataLen, then check the gauge's own copy before changing more fields. */
static esp_err_t _gauge_write_block(uint16_t address, const uint8_t *data, size_t size)
{
    uint8_t request[BQ_MAC_DATA_BYTES + 3] = {BQ_MAC, (uint8_t)address, address >> 8};
    memcpy(request + 3, data, size);
    esp_err_t err = i2c_master_transmit(s_gauge, request, size + 3, BQ_TIMEOUT_MS);
    if (err != ESP_OK)
    {
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(BQ_SETTLE_MS) + 1);
    const uint8_t commit[] = {BQ_MAC_SUM, _gauge_checksum(request + 1, size + 2), size + 4};
    err = i2c_master_transmit(s_gauge, commit, sizeof(commit), BQ_TIMEOUT_MS);
    vTaskDelay(pdMS_TO_TICKS(BQ_SETTLE_MS) + 1);
    if (err != ESP_OK)
    {
        return err;
    }
    uint8_t block[BQ_MAC_DATA_BYTES];
    err = _gauge_mac_read(address, block, sizeof(block));
    if (err == ESP_OK && memcmp(block, data, size) != 0)
    {
        LOG_W("BQ27220 RAM readback failed at 0x%04x", address);
        return ESP_ERR_INVALID_RESPONSE;
    }
    return err;
}

static esp_err_t _gauge_program_profile(uint16_t status)
{
    /* ESP-Mosaico BSP 6f4feff, onboard/battery.c: DHDC 501220 cell.
     * The fixed thresholds each include a one-second hold. The remaining
     * words are open-circuit mV at 0..100% depth of discharge in 10% steps. */
    static const uint8_t taper[] = {BQ_BE16(10)};
    static const uint8_t thresholds[] = {BQ_BE16(10), BQ_BE16(10), BQ_BE16(5)};
    static const uint8_t window[] = {BQ_BE16(BQ_NEAR_FULL_MAH)};
    static const uint8_t curve[] =
    {
        BQ_BE16(3300), 1, BQ_BE16(3466), 1, BQ_BE16(3552), 1,
        BQ_BE16(4191), BQ_BE16(4065), BQ_BE16(3971), BQ_BE16(3902),
        BQ_BE16(3842), BQ_BE16(3794), BQ_BE16(3755), BQ_BE16(3726),
        BQ_BE16(3695), BQ_BE16(3653), BQ_BE16(3357),
    };
    static const uint8_t profile[] =
    {
        BQ_BE16(BQ_CEDV_CONFIG), BQ_BE16(BQ_INITIAL_FCC_MAH), BQ_BE16(BOARD_GAUGE_DESIGN_MAH),
    };
    bool capacity_attempted = false;
    esp_err_t err = _gauge_access(&status, BQ_SEC_FULL);
    if (err != ESP_OK)
    {
        return err;
    }
    err = _gauge_control(BQ_ENTER_CFG);
    /* SLUUBD4A section 2.2.21 requires two seconds before polling. */
    vTaskDelay(pdMS_TO_TICKS(2000) + 1);
    if (err != ESP_OK)
    {
        goto exit;
    }
    err = _gauge_wait_status(BQ_CFGUPDATE | BQ_SEC_MASK, BQ_CFGUPDATE | BQ_SEC_FULL, &status);
    if (err == ESP_OK)
    {
        err = _gauge_write_block(BQ_DM_TAPER, taper, sizeof(taper));
    }
    if (err == ESP_OK)
    {
        err = _gauge_write_block(BQ_DM_CURRENT_THRESHOLDS, thresholds, sizeof(thresholds));
    }
    if (err == ESP_OK)
    {
        err = _gauge_write_block(BQ_DM_NEAR_FULL, window, sizeof(window));
    }
    if (err == ESP_OK)
    {
        err = _gauge_write_block(BQ_DM_FIXED_EDV, curve, sizeof(curve));
    }
    if (err == ESP_OK)
    {
        /* Publish the configuration and both capacities together, last.
         * Earlier interruptions leave a recognizable source for retry. */
        capacity_attempted = true;
        s_waiting_for_fcc = true;
        err = _gauge_write_block(BQ_DM_CONFIG, profile, sizeof(profile));
    }

exit:
    /* Even a failed ENTER transfer can have reached the gauge. */
    {
        const esp_err_t leave = _gauge_exit_update(capacity_attempted, &status);
        if (leave != ESP_OK)
        {
            LOG_E("BQ27220 configuration exit failed (%d)", (int)leave);
        }
        return err == ESP_OK ? leave : err;
    }
}

/* FullChargeCapacity is updated by CEDV on its own schedule (SLUUBD4A
 * section 2.10). INITCOMP and DesignCapacity can both be valid earlier. */
static esp_err_t _gauge_verify_capacity(uint16_t previous)
{
    uint16_t design = 0;
    uint16_t full = 0;
    for (unsigned attempt = 0; attempt < 4; ++attempt)
    {
        vTaskDelay(pdMS_TO_TICKS(BQ_STATUS_POLL_MS) + 1);
        esp_err_t err = _gauge_word(BQ_DESIGN_MAH, &design);
        if (err == ESP_OK)
        {
            err = _gauge_word(BQ_FULL_MAH, &full);
        }
        if (err != ESP_OK)
        {
            return err;
        }
        if (design == BOARD_GAUGE_DESIGN_MAH && full == BQ_INITIAL_FCC_MAH)
        {
            s_waiting_for_fcc = false;
            LOG_I("BQ27220 RAM design=%u->%umAh FCC=%umAh", previous, design, full);
            return ESP_OK;
        }
    }
    LOG_W("BQ27220 readback design=%umAh FCC=%umAh", design, full);
    return ESP_ERR_INVALID_RESPONSE;
}

esp_err_t board_gauge_configure_capacity(void)
{
    if (!s_gauge)
    {
        return ESP_ERR_NOT_FOUND;
    }
    uint8_t id[2];
    esp_err_t err = _gauge_mac_read(BQ_DEVICE_NUMBER, id, sizeof(id));
    if (err != ESP_OK || ((uint16_t)id[1] << 8 | id[0]) != BQ_DEVICE_ID)
    {
        return err == ESP_OK ? ESP_ERR_NOT_SUPPORTED : err;
    }
    uint16_t status;
    err = _gauge_word(BQ_OPERATION_STATUS, &status);
    if (err != ESP_OK || status == UINT16_MAX)
    {
        return err == ESP_OK ? ESP_ERR_INVALID_RESPONSE : err;
    }
    const bool interrupted = (status & BQ_CFGUPDATE) != 0;
    if (interrupted && (status & BQ_SEC_MASK) != BQ_SEC_FULL)
    {
        return ESP_ERR_INVALID_STATE;
    }
    if (!interrupted && (!(status & BQ_INITCOMP) || !(status & BQ_SEC_MASK)))
    {
        err = _gauge_wait_status(BQ_CFGUPDATE | BQ_INITCOMP, BQ_INITCOMP, &status);
        if (err != ESP_OK)
        {
            return err;
        }
    }

    uint16_t cell, design = 0;
    bool program = false;
    bool seal = (status & BQ_SEC_MASK) == BQ_SEC_FULL;
    if (interrupted)
    {
        /* A host reset may leave the gauge in setup. Reload the committed
         * values before deciding whether to finish a partial migration.
         * Defer sealing to avoid a second access transition during reinit. */
        err = _gauge_exit_update(true, &status);
        if (err != ESP_OK)
        {
            goto exit;
        }
    }
    err = _gauge_word(BQ_BATTERY_STATUS, &cell);
    if (err != ESP_OK)
    {
        goto exit;
    }
    if (cell == UINT16_MAX || !(cell & BQ_BATTPRES))
    {
        err = ESP_ERR_INVALID_STATE;
        goto exit;
    }
    err = _gauge_word(BQ_DESIGN_MAH, &design);
    if (err != ESP_OK)
    {
        goto exit;
    }
    if (design != BQ_FACTORY_MAH && design != BQ_INTERIM_MAH && design != BOARD_GAUGE_DESIGN_MAH)
    {
        err = ESP_ERR_NOT_SUPPORTED;
        goto exit;
    }
    if ((status & BQ_SEC_MASK) == BQ_SEC_SEALED)
    {
        seal = true;
        err = _gauge_access(&status, BQ_SEC_UNSEALED);
        if (err != ESP_OK)
        {
            goto exit;
        }
    }
    err = _gauge_check_profile(design, &program);
    if (err == ESP_OK && program)
    {
        seal = true;
        err = _gauge_program_profile(status);
    }

exit:
    if (seal)
    {
        const esp_err_t result = _gauge_seal(&status);
        if (result != ESP_OK)
        {
            LOG_E("BQ27220 seal failed (%d)", (int)result);
            if (err == ESP_OK)
            {
                err = result;
            }
        }
    }
    if (err == ESP_OK && program)
    {
        err = _gauge_verify_capacity(design);
    }
    return err;
}

/* BatteryStatus.DSG clears in relaxation too. GaugingStatus.DSG stays
 * set until the gauge enters charge mode (SLUUBD4A, sections 1.1.11 and 2.2.18). */
static esp_err_t _gauge_charging(bool *charging)
{
    uint8_t data[2];
    const esp_err_t result = _gauge_mac_read(BQ_GAUGING_STATUS, data, sizeof(data));
    if (result == ESP_OK)
    {
        *charging = !(data[0] & BQ_GAUGING_DSG);
    }
    return result;
}

esp_err_t board_gauge_read(bsp_power_info_t *info)
{
    if (info == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    *info = (bsp_power_info_t)
    {
        .battery_percent = -1
    };
    if (!s_gauge)
    {
        return ESP_ERR_NOT_FOUND;
    }

    uint16_t status;
    esp_err_t result = _gauge_word(BQ_BATTERY_STATUS, &status);
    if (result != ESP_OK || !(status & BQ_BATTPRES))
    {
        return result;
    }
    uint16_t mv, soc, current;
    result = _gauge_word(BQ_VOLTAGE, &mv);
    if (result == ESP_OK)
    {
        result = _gauge_word(BQ_STATE_OF_CHARGE, &soc);
    }
    if (result == ESP_OK)
    {
        result = _gauge_word(BQ_CURRENT, &current);
    }
    if (result != ESP_OK)
    {
        return result;
    }
    if (soc > 100U || mv == 0U || mv == UINT16_MAX)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }
    bool charging = false;
    if (!(status & (BQ_DSG | BQ_FC)) && (int16_t)current > 0)
    {
        result = _gauge_charging(&charging);
        if (result != ESP_OK)
        {
            return result;
        }
    }
    info->battery_voltage_mv = mv;
    info->battery_percent = (int8_t)soc;
    info->battery_full = (status & BQ_FC) && !(status & BQ_DSG);
    info->is_charging = charging;
    info->is_discharging = (status & BQ_DSG) && (int16_t)current < 0;
    info->battery_current_ma = (int16_t)current;
    info->battery_current_valid = true;
    return ESP_OK;
}
