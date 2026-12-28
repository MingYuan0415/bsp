#ifndef __ESP_SCCB_I2C_H__
#define __ESP_SCCB_I2C_H__

#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "esp_sccb_intf.h"

typedef struct
{
    int dev_addr_length;
    uint16_t device_address;
    uint32_t scl_speed_hz;
    uint32_t addr_bits_width;
    uint32_t val_bits_width;
} sccb_i2c_config_t;

esp_err_t sccb_new_i2c_io(i2c_master_bus_handle_t bus,
                          const sccb_i2c_config_t *config,
                          esp_sccb_io_handle_t *io);

#endif /* __ESP_SCCB_I2C_H__ */
