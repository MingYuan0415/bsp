#ifndef __BSP_USB_CONSOLE_H__
#define __BSP_USB_CONSOLE_H__

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Install the process-lifetime Mosaico CDC console before runtime boot.
 * @return ESP_OK on success, or a USB or allocation error.
 */
esp_err_t bsp_usb_console_start(void);

/** @brief True while a configured USB host is actively driving the bus. */
bool bsp_usb_bus_active(void);

/**
 * @brief Admit USB restart requests after runtime startup has completed.
 * Emit the runtime success or failure log next on the calling task. The
 * console reserves one complete log chunk for this message.
 * @param request Restart through runtime shutdown (true selects ROM download),
 *                or NULL for startup failure recovery.
 */
void bsp_usb_console_ready(esp_err_t (*request)(bool download));

/** @brief Enter the ROM downloader after the application has quiesced storage. */
void bsp_usb_restart_for_download(void);

#ifdef __cplusplus
}
#endif
#endif /* __BSP_USB_CONSOLE_H__ */
