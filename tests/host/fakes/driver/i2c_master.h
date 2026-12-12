#ifndef __DRIVER_I2C_MASTER_H__
#define __DRIVER_I2C_MASTER_H__

/** @brief Opaque host-test I2C master bus handle. */
#include <stdbool.h>
#include "esp_err.h"
#define I2C_NUM_0 0
#define I2C_CLK_SRC_DEFAULT 0
typedef void *i2c_master_bus_handle_t;
typedef struct
{
    int clk_source, i2c_port, scl_io_num, sda_io_num, glitch_ignore_cnt;
    struct
    {
        bool enable_internal_pullup;
    } flags;
} i2c_master_bus_config_t;
esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *config, i2c_master_bus_handle_t *bus);
esp_err_t i2c_del_master_bus(i2c_master_bus_handle_t bus);

#endif /* __DRIVER_I2C_MASTER_H__ */
