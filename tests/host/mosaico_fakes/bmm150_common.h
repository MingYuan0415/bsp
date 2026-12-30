#pragma once
#include "driver/i2c_master.h"

#define BMM150_OK 0
#define BMM150_INTF_RET_SUCCESS 0
#define BMM150_POWERMODE_SLEEP 3
#define BMM150_POWERMODE_NORMAL 0
#define BMM150_PRESETMODE_REGULAR 2
#define BMM150_SEL_DATA_RATE 1
#define BMM150_DATA_RATE_20HZ 5
#define BMM150_REG_DATA_READY_STATUS 0x48
#define BMM150_REG_DATA_X_LSB 0x42
#define BMM150_LEN_XYZR_DATA 8
#define BMM150_DRDY_STATUS_MSK 0x01
#define BMM150_DATA_X_MSK 0xF8
#define BMM150_DATA_Y_MSK 0xF8
#define BMM150_DATA_Z_MSK 0xFE

struct bmm150_dev
{
    void *intf_ptr;
    int8_t intf_rslt;
};

struct bmm150_settings
{
    uint8_t pwr_mode, preset_mode, data_rate;
};

struct bmm150_mag_data
{
    float x, y, z;
};

esp_err_t bmm150_interface_init_from_master_bus(struct bmm150_dev *dev, i2c_master_bus_handle_t bus,
        uint8_t address, uint32_t clock);
esp_err_t bmm150_interface_deinit_device(struct bmm150_dev *dev);
int8_t bmm150_init(struct bmm150_dev *dev);
int8_t bmm150_set_op_mode(const struct bmm150_settings *settings, struct bmm150_dev *dev);
int8_t bmm150_set_presetmode(struct bmm150_settings *settings, struct bmm150_dev *dev);
int8_t bmm150_set_sensor_settings(uint16_t desired_settings, const struct bmm150_settings *settings,
                                  struct bmm150_dev *dev);
int8_t bmm150_aux_mag_data(uint8_t *raw, struct bmm150_mag_data *data, const struct bmm150_dev *dev);
int8_t bmm150_get_regs(uint8_t reg_addr, uint8_t *reg_data, uint32_t len, struct bmm150_dev *dev);
