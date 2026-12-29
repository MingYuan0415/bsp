#define DBG_TAG "mosaico_camera"
#include "mt_log.h"

#include "board_camera.h"
#include "board_camera_descriptor.h"
#include "board_camera_dvp.h"
#include "driver/gpio.h"
#include "esp_cam_sensor.h"
#include "esp_sccb_i2c.h"
#include "esp_sccb_intf.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/usb_serial_jtag_ll.h"
#include "ov3640.h"
#include "sc101iot.h"

#define CAMERA_EEPROM_ADDRESS 0x50U
#define CAMERA_I2C_HZ 100000U
#define CAMERA_I2C_TIMEOUT_MS 100
#define CAMERA_RESET GPIO_NUM_53
#define CAMERA_PWDN GPIO_NUM_48
#define CAMERA_LIGHT GPIO_NUM_34
#define OV3640_FPS 30
#define SC101IOT_PAGE_SELECT 0xf0U
#define SC101IOT_WINDOW_PAGE 0x01U
#define SC101IOT_WINDOW_START 0x70U
#define SC101IOT_PCLK_PAGE 0x36U
#define SC101IOT_PCLK_DELAY 0x40U
#define SC101IOT_NATIVE_WIDTH 1280U
#define SC101IOT_NATIVE_HEIGHT 720U

/* Boot owns the slot and sensor. The camera worker alone operates the sensor
 * and light between start and stop. Only DVP waiters cross this boundary. */
static struct
{
    i2c_master_bus_handle_t bus;
    bool owns_bus;
    i2c_master_dev_handle_t eeprom;
    esp_sccb_io_handle_t sccb;
    esp_cam_sensor_device_t *sensor;
    const esp_cam_sensor_format_t *format;
    bool sc101iot;
    bool pins;
    bool usj_clock;
    bool usj_pad;
    uint32_t usj_interrupts;
    bool awake;
    bool streaming;
} s_camera;

static esp_err_t _camera_open_bus(const board_revision_t *revision, i2c_master_bus_handle_t onboard)
{
    if (revision->i2c_sda == GPIO_NUM_0 && revision->i2c_scl == GPIO_NUM_1)
    {
        s_camera.bus = onboard;
        return ESP_OK;
    }
    const i2c_master_bus_config_t config =
    {
        .i2c_port = I2C_NUM_1,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .sda_io_num = GPIO_NUM_0,
        .scl_io_num = GPIO_NUM_1,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t result = i2c_new_master_bus(&config, &s_camera.bus);
    s_camera.owns_bus = result == ESP_OK;
    return result;
}

static esp_err_t _camera_read_descriptor(void)
{
    const i2c_device_config_t config =
    {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = CAMERA_EEPROM_ADDRESS,
        .scl_speed_hz = CAMERA_I2C_HZ,
    };
    esp_err_t result = i2c_master_probe(s_camera.bus, CAMERA_EEPROM_ADDRESS, CAMERA_I2C_TIMEOUT_MS);
    if (result != ESP_OK)
    {
        return result;
    }
    result = i2c_master_bus_add_device(s_camera.bus, &config, &s_camera.eeprom);
    if (result != ESP_OK)
    {
        return result;
    }
    const uint8_t offset = 0;
    uint8_t raw[BOARD_CAMERA_DESCRIPTOR_BYTES];
    result = i2c_master_transmit_receive(s_camera.eeprom, &offset, sizeof(offset),
                                         raw, sizeof(raw), CAMERA_I2C_TIMEOUT_MS);
    esp_err_t removal = i2c_master_bus_rm_device(s_camera.eeprom);
    if (removal != ESP_OK)
    {
        return removal;
    }
    s_camera.eeprom = NULL;
    if (result != ESP_OK)
    {
        return result;
    }
    return board_camera_descriptor_valid(raw, sizeof(raw)) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

static esp_err_t _camera_output(gpio_num_t pin, gpio_mode_t mode, int level)
{
    const gpio_config_t config = {.pin_bit_mask = 1ULL << pin, .mode = mode};
    esp_err_t result = gpio_set_level(pin, level);
    if (result == ESP_OK)
    {
        result = gpio_config(&config);
    }
    if (result == ESP_OK)
    {
        result = gpio_sleep_sel_dis(pin);
    }
    return result;
}

/* D2 and the active-low light share the Serial/JTAG pads. The independent
 * HS OTG controller continues to provide the application CDC port. */
static esp_err_t _camera_claim_pins(void)
{
    esp_err_t result = _camera_output(CAMERA_LIGHT, GPIO_MODE_OUTPUT_OD, 1);
    if (result != ESP_OK)
    {
        return result;
    }
    s_camera.usj_clock = usb_serial_jtag_ll_module_is_enabled();
    if (!s_camera.usj_clock)
    {
        usb_serial_jtag_ll_enable_bus_clock(true);
    }
    s_camera.usj_pad = usb_serial_jtag_ll_phy_is_pad_enabled();
    s_camera.usj_interrupts = usb_serial_jtag_ll_get_intr_ena_status();
    usb_serial_jtag_ll_disable_intr_mask(USB_SERIAL_JTAG_LL_INTR_MASK);
    usb_serial_jtag_ll_phy_enable_pad(false);
    /* A retained secondary console still reads SOF status on every tick. */
#if !CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG_ENABLED
    usb_serial_jtag_ll_enable_bus_clock(false);
#endif
    s_camera.pins = true;

    result = _camera_output(CAMERA_RESET, GPIO_MODE_OUTPUT, 0);
    if (result == ESP_OK)
    {
        result = _camera_output(CAMERA_PWDN, GPIO_MODE_OUTPUT, 1);
    }
    return result;
}

static void _camera_release_pins(void)
{
    usb_serial_jtag_ll_enable_bus_clock(true);
    usb_serial_jtag_ll_phy_enable_pad(s_camera.usj_pad);
    usb_serial_jtag_ll_ena_intr_mask(s_camera.usj_interrupts);
    if (!s_camera.usj_clock)
    {
        usb_serial_jtag_ll_enable_bus_clock(false);
    }
    s_camera.pins = false;
}

static esp_err_t _camera_wake(void)
{
    /* Both modules have a local oscillator. Keep reset asserted during
     * power-up, including a full tick of margin at each transition. */
    vTaskDelay(pdMS_TO_TICKS(10) + 1);
    s_camera.awake = true;
    esp_err_t result = gpio_set_level(CAMERA_PWDN, 0);
    if (result == ESP_OK)
    {
        vTaskDelay(pdMS_TO_TICKS(20) + 1);
        result = gpio_set_level(CAMERA_RESET, 1);
        vTaskDelay(pdMS_TO_TICKS(20) + 1);
    }
    return result;
}

static esp_err_t _camera_sleep(void)
{
    esp_err_t reset = gpio_set_level(CAMERA_RESET, 0);
    esp_err_t result = gpio_set_level(CAMERA_PWDN, 1);
    s_camera.awake = result != ESP_OK || reset != ESP_OK;
    return reset != ESP_OK ? reset : result;
}

static esp_err_t _camera_detect(uint16_t address)
{
    if (i2c_master_probe(s_camera.bus, address, CAMERA_I2C_TIMEOUT_MS) != ESP_OK)
    {
        return ESP_ERR_NOT_FOUND;
    }
    const sccb_i2c_config_t io =
    {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = CAMERA_I2C_HZ,
        .addr_bits_width = 16,
        .val_bits_width = 8,
    };
    esp_err_t result = sccb_new_i2c_io(s_camera.bus, &io, &s_camera.sccb);
    if (result != ESP_OK)
    {
        return result;
    }
    esp_cam_sensor_config_t config =
    {
        .sccb_handle = s_camera.sccb,
        .xclk_pin = GPIO_NUM_NC,
        .reset_pin = GPIO_NUM_NC,
        .pwdn_pin = GPIO_NUM_NC,
        .sensor_port = ESP_CAM_SENSOR_DVP,
    };
    s_camera.sc101iot = address == SC101IOT_SCCB_ADDR;
    s_camera.sensor = s_camera.sc101iot ? sc101iot_detect(&config) : ov3640_detect(&config);
    if (s_camera.sensor == NULL)
    {
        result = esp_sccb_del_i2c_io(s_camera.sccb);
        if (result != ESP_OK)
        {
            return result;
        }
        s_camera.sccb = NULL;
        return ESP_ERR_NOT_FOUND;
    }
    esp_cam_sensor_format_array_t formats = {0};
    result = esp_cam_sensor_query_format(s_camera.sensor, &formats);
    if (result != ESP_OK)
    {
        return result;
    }
    for (uint32_t i = 0; i < formats.count; ++i)
    {
        const esp_cam_sensor_format_t *format = &formats.format_array[i];
        if (format->port != ESP_CAM_SENSOR_DVP || format->format != ESP_CAM_SENSOR_PIXFORMAT_YUV422_UYVY ||
                format->xclk != (s_camera.sc101iot ? 20000000 : 24000000))
        {
            continue;
        }
        if (s_camera.sc101iot && format->width == SC101IOT_NATIVE_WIDTH &&
                format->height == SC101IOT_NATIVE_HEIGHT && format->fps == 25)
        {
            s_camera.format = format;
            return ESP_OK;
        }
        if (format->width == BOARD_CAMERA_WIDTH && format->height == BOARD_CAMERA_HEIGHT &&
                format->fps == (s_camera.sc101iot ? 15 : OV3640_FPS))
        {
            s_camera.format = format;
        }
    }
    return s_camera.format != NULL ? ESP_OK : ESP_ERR_NOT_SUPPORTED;
}

/* The SC101IOT raw register ioctl takes an 8-bit offset in the current page.
 * Set the page explicitly after each mode table. */
static esp_err_t _camera_sc_page(uint8_t page)
{
    esp_cam_sensor_reg_val_t reg = {.regaddr = SC101IOT_PAGE_SELECT, .value = page};
    return esp_cam_sensor_ioctl(s_camera.sensor, ESP_CAM_SENSOR_IOC_S_REG, &reg);
}

static esp_err_t _camera_sc_write_verified(uint8_t address, uint8_t value)
{
    esp_cam_sensor_reg_val_t reg = {.regaddr = address, .value = value};
    esp_err_t result = esp_cam_sensor_ioctl(s_camera.sensor, ESP_CAM_SENSOR_IOC_S_REG, &reg);
    if (result == ESP_OK)
    {
        result = esp_cam_sensor_ioctl(s_camera.sensor, ESP_CAM_SENSOR_IOC_G_REG, &reg);
    }
    if (result == ESP_OK && reg.value != value)
    {
        return ESP_ERR_INVALID_RESPONSE;
    }
    return result;
}

static esp_err_t _camera_sc_pclk(void)
{
    esp_err_t result = _camera_sc_page(SC101IOT_PCLK_PAGE);
    esp_cam_sensor_reg_val_t reg = {.regaddr = SC101IOT_PCLK_DELAY};
    if (result == ESP_OK)
    {
        result = esp_cam_sensor_ioctl(s_camera.sensor, ESP_CAM_SENSOR_IOC_G_REG, &reg);
    }
    if (result != ESP_OK)
    {
        return result;
    }
    /* The S31 board needs zero PCLK delay. Preserve the other fields. */
    return _camera_sc_write_verified(SC101IOT_PCLK_DELAY, reg.value & ~3U);
}

/* The 15 fps table crops the native array. Reapply that window to the
 * 25 fps timing before starting DVP. Each third byte packs end:start MSBs. */
static esp_err_t _camera_sc_window(void)
{
    const uint16_t left = (SC101IOT_NATIVE_WIDTH - BOARD_CAMERA_WIDTH) / 2U;
    const uint16_t top = (SC101IOT_NATIVE_HEIGHT - BOARD_CAMERA_HEIGHT) / 2U;
    const uint16_t right = left + BOARD_CAMERA_WIDTH;
    const uint16_t bottom = top + BOARD_CAMERA_HEIGHT;
    const uint8_t window[] =
    {
        (uint8_t)left, (uint8_t)right, ((right >> 8) << 4) | (left >> 8),
        (uint8_t)top, (uint8_t)bottom, ((bottom >> 8) << 4) | (top >> 8),
    };
    esp_err_t result = _camera_sc_page(SC101IOT_WINDOW_PAGE);
    for (size_t i = 0; result == ESP_OK && i < sizeof(window); ++i)
    {
        result = _camera_sc_write_verified(SC101IOT_WINDOW_START + i, window[i]);
    }
    return result;
}

static esp_err_t _camera_configure(void)
{
    esp_err_t result = esp_cam_sensor_set_format(s_camera.sensor, s_camera.format);
    if (result == ESP_OK && s_camera.sc101iot)
    {
        if (s_camera.format->fps == 25)
        {
            result = _camera_sc_window();
        }
        if (result == ESP_OK)
        {
            result = _camera_sc_pclk();
        }
    }
    return result;
}

static bool _camera_available(void)
{
    return s_camera.format != NULL;
}

static esp_err_t _camera_light(bool enabled)
{
    if (!s_camera.streaming)
    {
        return ESP_ERR_INVALID_STATE;
    }
    return gpio_set_level(CAMERA_LIGHT, !enabled);
}

static esp_err_t _camera_stop(void)
{
    if (!s_camera.pins)
    {
        return ESP_OK;
    }
    esp_err_t light = gpio_set_level(CAMERA_LIGHT, 1);
    if (s_camera.streaming)
    {
        int stream = 0;
        if (esp_cam_sensor_ioctl(s_camera.sensor, ESP_CAM_SENSOR_IOC_S_STREAM, &stream) != ESP_OK)
        {
            LOG_W("stream stop failed, asserting hardware reset");
        }
        s_camera.streaming = false;
    }
    esp_err_t sleep = s_camera.awake ? _camera_sleep() : ESP_OK;
    esp_err_t result = board_camera_dvp_stop();
    if (result != ESP_OK)
    {
        return result;
    }
    return light != ESP_OK ? light : sleep;
}

static esp_err_t _camera_start(void)
{
    if (!_camera_available() || s_camera.awake)
    {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t result = _camera_wake();
    if (result == ESP_OK)
    {
        result = _camera_configure();
    }
    if (result == ESP_OK)
    {
        result = board_camera_dvp_start();
    }
    if (result == ESP_OK)
    {
        int stream = 1;
        result = esp_cam_sensor_ioctl(s_camera.sensor, ESP_CAM_SENSOR_IOC_S_STREAM, &stream);
        s_camera.streaming = result == ESP_OK;
    }
    if (result != ESP_OK)
    {
        esp_err_t cleanup = _camera_stop();
        if (cleanup != ESP_OK)
        {
            return cleanup;
        }
    }
    return result;
}

esp_err_t board_camera_init(const board_revision_t *revision, i2c_master_bus_handle_t bus,
                            bsp_capabilities_t *capabilities)
{
    static const bsp_camera_ops_t ops =
    {
        .is_available = _camera_available,
        .start = _camera_start,
        .stop = _camera_stop,
        .acquire_frame = board_camera_dvp_acquire,
        .release_frame = board_camera_dvp_release,
        .set_light = _camera_light,
        .max_fps = OV3640_FPS,
    };
    if (revision == NULL || bus == NULL || capabilities == NULL)
    {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_camera.bus != NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t result = _camera_open_bus(revision, bus);
    if (result == ESP_OK)
    {
        result = _camera_read_descriptor();
    }
    if (result == ESP_OK)
    {
        result = _camera_claim_pins();
    }
    if (result == ESP_OK)
    {
        result = _camera_wake();
    }
    if (result == ESP_OK)
    {
        /* EEPROM identifies the module class. SCCB chip IDs select the driver. */
        result = _camera_detect(OV3640_SCCB_ADDR);
        if (result == ESP_ERR_NOT_FOUND)
        {
            result = _camera_detect(SC101IOT_SCCB_ADDR);
        }
    }
    if (result == ESP_OK)
    {
        result = _camera_sleep();
    }
    if (result != ESP_OK)
    {
        LOG_I("H2 camera unavailable: %s", esp_err_to_name(result));
        return board_camera_deinit();
    }
    result = bsp_hal_register_camera(&ops);
    if (result == ESP_OK)
    {
        *capabilities |= BSP_CAPABILITY_CAMERA;
        LOG_I("H2 %s %ux%u UYVY at %u fps", s_camera.sensor->name, BOARD_CAMERA_WIDTH,
              BOARD_CAMERA_HEIGHT, (unsigned)s_camera.format->fps);
    }
    return result;
}

esp_err_t board_camera_deinit(void)
{
    esp_err_t result = _camera_stop();
    if (result != ESP_OK)
    {
        return result;
    }
    if (s_camera.sensor != NULL)
    {
        result = esp_cam_sensor_del_dev(s_camera.sensor);
        if (result != ESP_OK)
        {
            return result;
        }
        s_camera.sensor = NULL;
        s_camera.format = NULL;
    }
    if (s_camera.sccb != NULL)
    {
        result = esp_sccb_del_i2c_io(s_camera.sccb);
        if (result != ESP_OK)
        {
            return result;
        }
        s_camera.sccb = NULL;
    }
    if (s_camera.pins)
    {
        _camera_release_pins();
    }
    if (s_camera.eeprom != NULL)
    {
        result = i2c_master_bus_rm_device(s_camera.eeprom);
        if (result != ESP_OK)
        {
            return result;
        }
        s_camera.eeprom = NULL;
    }
    if (s_camera.owns_bus)
    {
        result = i2c_del_master_bus(s_camera.bus);
        if (result != ESP_OK)
        {
            return result;
        }
        s_camera.owns_bus = false;
    }
    s_camera.bus = NULL;
    return ESP_OK;
}
