#ifndef __ESP_SCCB_INTF_H__
#define __ESP_SCCB_INTF_H__

#include "esp_err.h"

typedef void *esp_sccb_io_handle_t;

esp_err_t esp_sccb_del_i2c_io(esp_sccb_io_handle_t io);

#endif /* __ESP_SCCB_INTF_H__ */
