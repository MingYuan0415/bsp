#ifndef __HAL_USB_SERIAL_JTAG_LL_H__
#define __HAL_USB_SERIAL_JTAG_LL_H__

#include <stdbool.h>
#include <stdint.h>

#define USB_SERIAL_JTAG_LL_INTR_MASK 0xffffU

bool usb_serial_jtag_ll_phy_is_pad_enabled(void);
bool usb_serial_jtag_ll_module_is_enabled(void);
uint32_t usb_serial_jtag_ll_get_intr_ena_status(void);
void usb_serial_jtag_ll_phy_enable_pad(bool enable);
void usb_serial_jtag_ll_enable_bus_clock(bool enable);
void usb_serial_jtag_ll_disable_intr_mask(uint32_t mask);
void usb_serial_jtag_ll_ena_intr_mask(uint32_t mask);

#endif /* __HAL_USB_SERIAL_JTAG_LL_H__ */
