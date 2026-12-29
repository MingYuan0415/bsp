#include <assert.h>
#include <string.h>

#include "board_camera.h"
#include "board_camera_descriptor.h"
#include "board_camera_dvp.h"
#include "driver/gpio.h"
#include "esp_cam_sensor.h"
#include "esp_sccb_i2c.h"
#include "freertos/task.h"
#include "hal/usb_serial_jtag_ll.h"
#include "ov3640.h"
#include "sc101iot.h"

static struct
{
    int onboard;
    int external;
    bool separate;
    unsigned address;
    bool descriptor;
    bool corrupted;
    bool wrong_id;
    bool wrong_format;
    bool fail_pclk;
    bool fail_page;
    bool fail_read;
    bool wrong_readback;
    bool hd;
    bool vga;
    bool reverse_formats;
    bool bad_hd_xclk;
    bool bad_hd_size;
    bool fail_window;
    bool fail_window_read;
    bool ignore_window;
    unsigned window_reads;
    uint8_t window[6];
    unsigned page;
    unsigned reg40;
    unsigned width;
    bool fail_bus_delete;
    bool fail_dvp;
    bool streaming;
    bool dvp;
    unsigned sccb;
    unsigned flash;
    unsigned levels[64];
    unsigned configured;
    unsigned pclk_writes;
    bool pad;
    bool clock;
    uint32_t mask;
    const bsp_camera_ops_t *ops;
} s;

static esp_cam_sensor_device_t s_device = {.name = "sensor"};
static esp_cam_sensor_format_t s_formats[2];
static const uint8_t s_vga_window[] = {0x40, 0xc0, 0x31, 0x78, 0x58, 0x20};

const char *esp_err_to_name(esp_err_t error)
{
    (void)error;
    return "error";
}

void vTaskDelay(TickType_t ticks)
{
    assert(ticks >= 10);
}

static void _check_bus(void *bus)
{
    assert(bus == (s.separate ? &s.external : &s.onboard));
}

esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *cfg, i2c_master_bus_handle_t *bus)
{
    assert(cfg->i2c_port == I2C_NUM_1 && s.separate && !s.external);
    assert(cfg->sda_io_num == 0 && cfg->scl_io_num == 1 && cfg->flags.enable_internal_pullup);
    s.external = 1;
    *bus = &s.external;
    return ESP_OK;
}

esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t bus)
{
    assert(s.separate && bus == &s.external && s.external && !s.sccb && !s.dvp);
    if (s.fail_bus_delete)
    {
        return ESP_FAIL;
    }
    s.external = 0;
    return ESP_OK;
}

esp_err_t i2c_master_probe(i2c_master_bus_handle_t bus, uint16_t address, int timeout_ms)
{
    _check_bus(bus);
    assert(timeout_ms > 0);
    if (address == 0x50)
    {
        assert(!s.configured);
        return s.descriptor ? ESP_OK : ESP_ERR_NOT_FOUND;
    }
    assert(s.levels[53] && !s.levels[48] && s.levels[34]);
    return address == s.address ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t *config,
                                    i2c_master_dev_handle_t *out)
{
    _check_bus(bus);
    assert(config->device_address == 0x50 && config->scl_speed_hz == 100000);
    *out = &s.descriptor;
    return ESP_OK;
}

esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t device, const uint8_t *tx,
                                      size_t tx_size, uint8_t *raw, size_t len, int timeout)
{
    assert(device == &s.descriptor && tx_size == 1 && *tx == 0 && timeout > 0);
    assert(len == BOARD_CAMERA_DESCRIPTOR_BYTES);
    memset(raw, 0, len);
    memcpy(raw, "ESP\x07", 4);
    raw[0x34] = 0x75;
    raw[0x35] = 0x7a;
    raw[0x3e] = 0x40;
    raw[0x3f] = 0x0b;
    raw[0x84] = 0x24;
    raw[0x85] = s.corrupted ? 0 : 0x09;
    return ESP_OK;
}

esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t device)
{
    assert(device == &s.descriptor);
    return ESP_OK;
}

int gpio_set_level(gpio_num_t pin, unsigned level)
{
    assert(s.descriptor && !s.corrupted && (pin == 34 || pin == 48 || pin == 53));
    if (pin == 34 && !level)
    {
        assert(s.streaming && s.dvp);
        ++s.flash;
    }
    if (pin == 48 && !level)
    {
        assert(!s.levels[53]);
    }
    s.levels[pin] = level;
    return ESP_OK;
}

int gpio_config(const gpio_config_t *config)
{
    const int pin = __builtin_ctzll(config->pin_bit_mask);
    assert(pin == 34 || pin == 48 || pin == 53);
    assert(config->mode == (pin == 34 ? GPIO_MODE_OUTPUT_OD : GPIO_MODE_OUTPUT));
    assert(s.levels[pin] == (pin != 53));
    ++s.configured;
    return ESP_OK;
}

int gpio_sleep_sel_dis(gpio_num_t pin)
{
    assert(pin == 34 || pin == 48 || pin == 53);
    return ESP_OK;
}

bool usb_serial_jtag_ll_module_is_enabled(void)
{
    return s.clock;
}

bool usb_serial_jtag_ll_phy_is_pad_enabled(void)
{
    assert(s.clock);
    return s.pad;
}

uint32_t usb_serial_jtag_ll_get_intr_ena_status(void)
{
    assert(s.clock);
    return s.mask;
}

void usb_serial_jtag_ll_phy_enable_pad(bool enable)
{
    assert(s.clock && s.levels[34]);
    s.pad = enable;
}

void usb_serial_jtag_ll_enable_bus_clock(bool enable)
{
    s.clock = enable;
}

void usb_serial_jtag_ll_disable_intr_mask(uint32_t mask)
{
    assert(s.clock);
    s.mask &= ~mask;
}

void usb_serial_jtag_ll_ena_intr_mask(uint32_t mask)
{
    assert(s.clock);
    s.mask |= mask;
}

esp_err_t sccb_new_i2c_io(i2c_master_bus_handle_t bus, const sccb_i2c_config_t *config,
                          esp_sccb_io_handle_t *io)
{
    _check_bus(bus);
    assert(!s.pad && !s.mask && !s.sccb && config->device_address == s.address);
    assert(config->scl_speed_hz == 100000 && config->addr_bits_width == 16 && config->val_bits_width == 8);
    s.sccb = config->device_address;
    *io = &s.sccb;
    return ESP_OK;
}

esp_err_t esp_sccb_del_i2c_io(esp_sccb_io_handle_t io)
{
    assert(io == &s.sccb && s.sccb != 0 && !s.dvp);
    s.sccb = 0;
    return ESP_OK;
}

static esp_cam_sensor_device_t *_detect(esp_cam_sensor_config_t *config, unsigned address)
{
    assert(config->sccb_handle == &s.sccb && s.sccb == address);
    assert(config->sensor_port == ESP_CAM_SENSOR_DVP && config->xclk_pin == GPIO_NUM_NC);
    assert(config->pwdn_pin == GPIO_NUM_NC && config->reset_pin == GPIO_NUM_NC);
    return s.wrong_id ? NULL : &s_device;
}

esp_cam_sensor_device_t *ov3640_detect(esp_cam_sensor_config_t *config)
{
    return _detect(config, OV3640_SCCB_ADDR);
}

esp_cam_sensor_device_t *sc101iot_detect(esp_cam_sensor_config_t *config)
{
    return _detect(config, SC101IOT_SCCB_ADDR);
}

esp_err_t esp_cam_sensor_query_format(esp_cam_sensor_device_t *dev, esp_cam_sensor_format_array_t *formats)
{
    assert(dev == &s_device);
    const bool sc = s.address == SC101IOT_SCCB_ADDR;
    const esp_cam_sensor_format_t vga =
    {
        .port = ESP_CAM_SENSOR_DVP,
        .format = ESP_CAM_SENSOR_PIXFORMAT_YUV422_UYVY,
        .xclk = sc ? 20000000 : 24000000,
        .width = s.wrong_format ? 1280 : 640,
        .height = 480,
        .fps = sc ? 15 : 30,
    };
    const esp_cam_sensor_format_t hd =
    {
        .port = ESP_CAM_SENSOR_DVP,
        .format = ESP_CAM_SENSOR_PIXFORMAT_YUV422_UYVY,
        .xclk = s.bad_hd_xclk ? 24000000 : 20000000,
        .width = 1280,
        .height = s.bad_hd_size ? 712 : 720,
        .fps = 25,
    };
    unsigned n = 0;
    if (sc && s.hd && s.reverse_formats)
    {
        s_formats[n++] = hd;
    }
    if (s.vga)
    {
        s_formats[n++] = vga;
    }
    if (sc && s.hd && !s.reverse_formats)
    {
        s_formats[n++] = hd;
    }
    formats->count = n;
    formats->format_array = s_formats;
    return ESP_OK;
}

esp_err_t esp_cam_sensor_set_format(esp_cam_sensor_device_t *dev, const esp_cam_sensor_format_t *format)
{
    assert(dev == &s_device && (format == &s_formats[0] || format == &s_formats[1]));
    assert(!s.streaming && s.levels[53] && !s.levels[48] && s.levels[34]);
    s.page = 0x31;
    s.reg40 = 0xaf;
    s.pclk_writes = 0;
    s.width = format->width;
    memset(s.window, 0, sizeof(s.window));
    s.window_reads = 0;
    return ESP_OK;
}

esp_err_t esp_cam_sensor_ioctl(esp_cam_sensor_device_t *dev, uint32_t cmd, void *arg)
{
    assert(dev == &s_device);
    if (cmd == ESP_CAM_SENSOR_IOC_S_STREAM)
    {
        assert(s.dvp);
        s.streaming = *(int *)arg != 0;
        return ESP_OK;
    }
    esp_cam_sensor_reg_val_t *reg = arg;
    assert(s.address == SC101IOT_SCCB_ADDR && reg->regaddr <= 0xff);
    if (cmd == ESP_CAM_SENSOR_IOC_S_REG && reg->regaddr == 0xf0)
    {
        assert(reg->value == 0x36 || reg->value == 1);
        if (s.fail_page)
        {
            return ESP_FAIL;
        }
        s.page = reg->value;
        return ESP_OK;
    }
    if (reg->regaddr >= 0x70 && reg->regaddr <= 0x75)
    {
        const unsigned index = reg->regaddr - 0x70;
        assert(s.page == 1 && s.width == 1280 && !s.dvp);
        if (cmd == ESP_CAM_SENSOR_IOC_G_REG)
        {
            if (s.fail_window_read)
            {
                return ESP_FAIL;
            }
            reg->value = s.window[index];
            s.window_reads |= 1U << index;
            return ESP_OK;
        }
        assert(cmd == ESP_CAM_SENSOR_IOC_S_REG && reg->value == s_vga_window[index]);
        if (s.fail_window && index == 3)
        {
            return ESP_FAIL;
        }
        if (!s.ignore_window || index != 5)
        {
            s.window[index] = reg->value;
        }
        return ESP_OK;
    }
    assert(reg->regaddr == 0x40 && s.page == 0x36);
    if (cmd == ESP_CAM_SENSOR_IOC_G_REG)
    {
        if (s.fail_read)
        {
            return ESP_FAIL;
        }
        reg->value = s.wrong_readback && s.reg40 == 0xac ? 0xad : s.reg40;
        return ESP_OK;
    }
    assert(cmd == ESP_CAM_SENSOR_IOC_S_REG && reg->value == 0xac);
    if (s.fail_pclk)
    {
        return ESP_FAIL;
    }
    s.reg40 = reg->value;
    ++s.pclk_writes;
    return ESP_OK;
}

esp_err_t esp_cam_sensor_del_dev(esp_cam_sensor_device_t *dev)
{
    assert(dev == &s_device && s.sccb && !s.dvp && !s.streaming);
    return ESP_OK;
}

esp_err_t board_camera_dvp_start(void)
{
    assert(!s.dvp && !s.streaming);
    if (s.address == SC101IOT_SCCB_ADDR)
    {
        assert(s.pclk_writes == 1 && s.reg40 == 0xac);
        if (s.width == 1280)
        {
            assert(s.window_reads == 0x3f && !memcmp(s.window, s_vga_window, sizeof(s_vga_window)));
        }
    }
    s.dvp = true;
    return s.fail_dvp ? ESP_ERR_NO_MEM : ESP_OK;
}

esp_err_t board_camera_dvp_stop(void)
{
    assert(!s.streaming && s.levels[34]);
    s.dvp = false;
    return ESP_OK;
}

esp_err_t board_camera_dvp_acquire(bsp_camera_frame_t *frame, uint32_t timeout_ms)
{
    (void)frame;
    (void)timeout_ms;
    return ESP_ERR_TIMEOUT;
}

esp_err_t board_camera_dvp_release(bsp_camera_frame_t *frame)
{
    (void)frame;
    return ESP_OK;
}

esp_err_t bsp_hal_register_camera(const bsp_camera_ops_t *ops)
{
    assert(ops->is_available() && ops->start && ops->stop && ops->set_light);
    assert(ops->max_fps == 30U);
    assert(ops->acquire_frame == board_camera_dvp_acquire && ops->release_frame == board_camera_dvp_release);
    assert(s.configured == 3 && s.levels[48] && !s.levels[53] && s.levels[34] && !s.streaming);
    s.ops = ops;
    return ESP_OK;
}

static void _setup(bool separate, unsigned address)
{
    memset(&s, 0, sizeof(s));
    s.separate = separate;
    s.descriptor = true;
    s.address = address;
    s.pad = true;
    s.vga = true;
    s.clock = separate;
    s.mask = 0x315U;
}

static void _init(bool present)
{
    const board_revision_t *revision = board_revision_lookup(s.separate ? 0x0102 : 0x0100);
    bsp_capabilities_t caps = BSP_CAPABILITY_NAND;
    assert(board_camera_init(revision, &s.onboard, &caps) == ESP_OK);
    assert(caps == (BSP_CAPABILITY_NAND | (present ? BSP_CAPABILITY_CAMERA : 0)));
    assert((s.ops != NULL) == present);
    assert(s.external == (present && s.separate));
}

static void _close(void)
{
    assert(board_camera_deinit() == ESP_OK && board_camera_deinit() == ESP_OK);
    assert(!s.sccb && !s.external && !s.streaming && !s.dvp);
    assert(s.pad && s.clock == s.separate && s.mask == 0x315U);
}

static void _test_module(bool separate, unsigned address)
{
    _setup(separate, address);
    _init(true);
    assert(s.ops->set_light(true) == ESP_ERR_INVALID_STATE);
    if (address == SC101IOT_SCCB_ADDR)
    {
        bool *faults[] = {&s.fail_page, &s.fail_read, &s.fail_pclk, &s.wrong_readback};
        for (unsigned i = 0; i < sizeof(faults) / sizeof(faults[0]); ++i)
        {
            *faults[i] = true;
            const esp_err_t expected = s.wrong_readback ? ESP_ERR_INVALID_RESPONSE : ESP_FAIL;
            assert(s.ops->start() == expected && !s.dvp && !s.streaming && s.levels[48]);
            *faults[i] = false;
            assert(s.ops->start() == ESP_OK && s.dvp && s.streaming);
            assert(s.ops->stop() == ESP_OK && !s.dvp && s.levels[48]);
        }
    }
    s.fail_dvp = true;
    assert(s.ops->start() == ESP_ERR_NO_MEM && !s.dvp && s.levels[48]);
    s.fail_dvp = false;
    assert(s.ops->start() == ESP_OK && s.dvp && s.streaming);
    assert(s.ops->start() == ESP_ERR_INVALID_STATE);
    assert(s.ops->set_light(true) == ESP_OK && !s.levels[34]);
    assert(s.ops->stop() == ESP_OK && !s.dvp && s.levels[34] && s.levels[48]);
    assert(s.ops->start() == ESP_OK && s.flash == 1);
    assert(s.pclk_writes == (address == SC101IOT_SCCB_ADDR ? 1U : 0U));
    if (separate)
    {
        s.fail_bus_delete = true;
        assert(board_camera_deinit() == ESP_FAIL && s.external && !s.sccb && !s.dvp);
        s.fail_bus_delete = false;
    }
    _close();
}

static void _test_sc_hd(bool separate)
{
    for (unsigned order = 0; order < 2; ++order)
    {
        _setup(separate, SC101IOT_SCCB_ADDR);
        s.hd = true;
        s.reverse_formats = order;
        _init(true);
        assert(s.ops->start() == ESP_OK && s.width == 1280);
        assert(s.ops->stop() == ESP_OK);
        _close();
    }
    for (unsigned bad = 0; bad < 2; ++bad)
    {
        _setup(separate, SC101IOT_SCCB_ADDR);
        s.hd = true;
        s.bad_hd_xclk = bad == 0;
        s.bad_hd_size = bad == 1;
        _init(true);
        assert(s.ops->start() == ESP_OK && s.width == 640);
        assert(s.ops->stop() == ESP_OK);
        _close();
    }
    _setup(separate, SC101IOT_SCCB_ADDR);
    s.hd = true;
    s.vga = false;
    _init(true);
    assert(s.ops->start() == ESP_OK && s.width == 1280);
    assert(s.ops->stop() == ESP_OK);
    _close();

    bool *faults[] = {&s.fail_window, &s.ignore_window, &s.fail_window_read, &s.fail_page};
    for (unsigned i = 0; i < sizeof(faults) / sizeof(faults[0]); ++i)
    {
        _setup(separate, SC101IOT_SCCB_ADDR);
        s.hd = true;
        _init(true);
        *faults[i] = true;
        const esp_err_t expected = s.ignore_window ? ESP_ERR_INVALID_RESPONSE : ESP_FAIL;
        assert(s.ops->start() == expected && !s.dvp && !s.streaming && s.levels[48]);
        *faults[i] = false;
        assert(s.ops->start() == ESP_OK && s.dvp && s.streaming && s.width == 1280);
        assert(s.ops->stop() == ESP_OK);
        _close();
    }
}

int main(void)
{
    for (unsigned i = 0; i < 2; ++i)
    {
        _setup(i, OV3640_SCCB_ADDR);
        s.descriptor = false;
        _init(false);
        assert(!s.configured);
        _close();
        _setup(i, SC101IOT_SCCB_ADDR);
        s.corrupted = true;
        _init(false);
        assert(!s.configured);
        _close();
        _setup(i, OV3640_SCCB_ADDR);
        s.wrong_id = true;
        _init(false);
        _close();
        _setup(i, SC101IOT_SCCB_ADDR);
        s.wrong_format = true;
        _init(false);
        _close();
        _test_module(i, OV3640_SCCB_ADDR);
        _test_module(i, SC101IOT_SCCB_ADDR);
        _test_sc_hd(i);
    }
    return 0;
}
