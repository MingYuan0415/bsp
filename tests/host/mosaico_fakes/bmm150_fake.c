#include <assert.h>
#include "bmm150_common.h"
#include "mosaico_motion.h"

typedef struct
{
    bool attached, normal, preset, error, ready, fail_sleep;
    uint8_t data_rate;
    struct bmm150_mag_data sample;
} bmm150_fake_t;

static bmm150_fake_t s_bmm150[2];

static bmm150_fake_t *_bmm150_slot(struct bmm150_dev *dev)
{
    assert(dev != NULL && dev->intf_ptr != NULL);
    bmm150_fake_t *slot = dev->intf_ptr;
    assert(slot->attached);
    return slot;
}

esp_err_t bmm150_interface_init_from_master_bus(struct bmm150_dev *dev, i2c_master_bus_handle_t bus,
        uint8_t address, uint32_t clock)
{
    assert(dev != NULL && bus != NULL);
    assert((address == 0x11 || address == 0x12) && clock == 400000);
    unsigned index = address - 0x11;
    assert(!s_bmm150[index].attached);
    s_bmm150[index].attached = true;
    s_bmm150[index].ready = true;
    s_bmm150[index].normal = s_bmm150[index].preset = false;
    s_bmm150[index].data_rate = 0;
    dev->intf_ptr = &s_bmm150[index];
    return ESP_OK;
}

esp_err_t bmm150_interface_deinit_device(struct bmm150_dev *dev)
{
    bmm150_fake_t *slot = _bmm150_slot(dev);
    assert(!slot->normal);
    *slot = (bmm150_fake_t)
    {
        0
    };
    dev->intf_ptr = NULL;
    return ESP_OK;
}

int8_t bmm150_init(struct bmm150_dev *dev)
{
    bmm150_fake_t *slot = _bmm150_slot(dev);
    slot->normal = slot->preset = false;
    slot->data_rate = 0;
    return BMM150_OK;
}

int8_t bmm150_set_op_mode(const struct bmm150_settings *settings, struct bmm150_dev *dev)
{
    assert(settings != NULL);
    bmm150_fake_t *slot = _bmm150_slot(dev);
    assert(settings->pwr_mode == BMM150_POWERMODE_SLEEP ||
           settings->pwr_mode == BMM150_POWERMODE_NORMAL);
    if (settings->pwr_mode == BMM150_POWERMODE_NORMAL)
    {
        assert(slot->preset || settings->preset_mode == BMM150_PRESETMODE_REGULAR);
        assert(slot->data_rate == BMM150_DATA_RATE_20HZ);
    }
    if (settings->pwr_mode == BMM150_POWERMODE_SLEEP && slot->fail_sleep)
    {
        slot->fail_sleep = false;
        return -1;
    }
    slot->normal = settings->pwr_mode == BMM150_POWERMODE_NORMAL;
    return BMM150_OK;
}

int8_t bmm150_set_presetmode(struct bmm150_settings *settings, struct bmm150_dev *dev)
{
    assert(settings != NULL);
    bmm150_fake_t *slot = _bmm150_slot(dev);
    assert(settings->preset_mode == BMM150_PRESETMODE_REGULAR);
    slot->preset = true;
    return BMM150_OK;
}

int8_t bmm150_set_sensor_settings(uint16_t desired_settings, const struct bmm150_settings *settings,
                                  struct bmm150_dev *dev)
{
    assert(settings != NULL);
    bmm150_fake_t *slot = _bmm150_slot(dev);
    assert(desired_settings == BMM150_SEL_DATA_RATE && slot->preset && !slot->normal);
    assert(settings->data_rate == BMM150_DATA_RATE_20HZ);
    slot->data_rate = settings->data_rate;
    return BMM150_OK;
}

int8_t bmm150_read_mag_data(struct bmm150_mag_data *data, struct bmm150_dev *dev)
{
    assert(data != NULL);
    bmm150_fake_t *slot = _bmm150_slot(dev);
    assert(slot->normal);
    *data = slot->sample;
    return slot->error ? -1 : BMM150_OK;
}

void mosaico_magnet_sample(unsigned index, float x, float y, float z, bool error)
{
    assert(index < 2);
    s_bmm150[index].sample = (struct bmm150_mag_data)
    {
        x, y, z
    };
    s_bmm150[index].error = error;
}

int8_t bmm150_get_regs(uint8_t reg_addr, uint8_t *reg_data, uint32_t len, struct bmm150_dev *dev)
{
    assert(reg_data != NULL && reg_addr == BMM150_REG_DATA_READY_STATUS && len == 1);
    bmm150_fake_t *slot = _bmm150_slot(dev);
    *reg_data = slot->ready ? BMM150_DRDY_STATUS_MSK : 0;
    return BMM150_OK;
}

void mosaico_magnet_ready(unsigned index, bool ready)
{
    assert(index < 2);
    s_bmm150[index].ready = ready;
}

void mosaico_magnet_fail_sleep(unsigned index)
{
    assert(index < 2);
    s_bmm150[index].fail_sleep = true;
}

void mosaico_magnet_assert_running(unsigned mask)
{
    for (unsigned i = 0; i < 2; ++i)
    {
        bool running = s_bmm150[i].attached && s_bmm150[i].normal;
        assert(running == ((mask & (1u << i)) != 0));
    }
}

void mosaico_magnet_assert_released(void)
{
    for (unsigned i = 0; i < 2; ++i)
    {
        assert(!s_bmm150[i].attached && !s_bmm150[i].normal);
    }
}
