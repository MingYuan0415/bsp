#ifndef __DRIVER_I2C_MASTER_H__
#define __DRIVER_I2C_MASTER_H__

/** @brief Opaque host-test I2C master bus handle. */
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#define I2C_NUM_0 0
#define I2C_NUM_1 1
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

#define I2C_ADDR_BIT_LEN_7 0
typedef void *i2c_master_dev_handle_t;
typedef struct
{
    int dev_addr_length;
    uint16_t device_address;
    uint32_t scl_speed_hz;
} i2c_device_config_t;

esp_err_t i2c_master_probe(i2c_master_bus_handle_t bus, uint16_t address, int timeout_ms);
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t *config,
                                    i2c_master_dev_handle_t *out);
esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t device);
esp_err_t i2c_master_transmit(i2c_master_dev_handle_t device, const uint8_t *out, size_t out_size, int timeout_ms);
esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t device,
                                      const uint8_t *out, size_t out_size,
                                      uint8_t *in, size_t in_size, int timeout_ms);
#endif /* __DRIVER_I2C_MASTER_H__ */
