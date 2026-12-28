#define DBG_TAG "mosaico_usb"
#include "mt_log.h"

#include "board_usb_sequence.h"
#include "bsp_usb_console.h"
#include "device/dcd.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/usb_utmi_ll.h"
#include "soc/lp_system_reg.h"
#include "soc/soc.h"
#include "tinyusb.h"
#include "tinyusb_cdc_acm.h"
#include "tinyusb_default_config.h"
#include "tusb.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#define USB_LOG_CAPACITY (16U * 1024U)
#define USB_LOG_CHUNK 384U
#define USB_CDC TINYUSB_CDC_ACM_0

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static uint8_t s_log[USB_LOG_CAPACITY];
static size_t s_head;
static size_t s_length;
static board_usb_sequence_t s_sequence;
typedef enum usb_request
{
    USB_REQUEST_NONE,
    USB_REQUEST_RESTART,
    USB_REQUEST_DOWNLOAD,
} usb_request_t;

static atomic_int s_requested;
static atomic_bool s_ready;
static atomic_bool s_rom;
static atomic_bool s_shutdown;
static esp_err_t (*s_request)(bool download);
static _Atomic(vprintf_like_t) s_previous;

/* Preserve the beginning of boot even when Windows or usbipd is still
 * enumerating. Producers never wait for the host or call the CDC stack. */
static int _usb_log(const char *format, va_list args)
{
    char bytes[USB_LOG_CHUNK];
    va_list copy;
    va_copy(copy, args);
    const int length = vsnprintf(bytes, sizeof(bytes), format, copy);
    va_end(copy);
    if (length > 0)
    {
        const size_t count = (size_t)length < sizeof(bytes) ? (size_t)length : sizeof(bytes) - 1U;
        taskENTER_CRITICAL(&s_lock);
        if (count <= sizeof(s_log) - s_length)
        {
            size_t tail = (s_head + s_length) % sizeof(s_log);
            size_t first = sizeof(s_log) - tail;
            if (first > count)
            {
                first = count;
            }
            memcpy(&s_log[tail], bytes, first);
            memcpy(s_log, bytes + first, count - first);
            s_length += count;
        }
        taskEXIT_CRITICAL(&s_lock);
    }
    vprintf_like_t previous = atomic_load(&s_previous);
    return previous ? previous(format, args) : length;
}

static void _usb_line(int itf, cdcacm_event_t *event)
{
    (void)itf;
    const cdcacm_event_line_state_changed_data_t line = event->line_state_changed_data;
    if (board_usb_sequence_feed(&s_sequence, line.dtr, line.rts, esp_timer_get_time()))
    {
        atomic_store(&s_requested, USB_REQUEST_DOWNLOAD);
    }
}

static void _usb_rx(int itf, cdcacm_event_t *event)
{
    (void)event;
    uint8_t data[64];
    size_t size = 0;
    while (tinyusb_cdcacm_read(itf, data, sizeof(data), &size) == ESP_OK && size != 0)
    {
        for (size_t i = 0; i < size; ++i)
        {
            if (board_usb_restart_feed(&s_sequence, data[i]))
            {
                int expected = USB_REQUEST_NONE;
                atomic_compare_exchange_strong(&s_requested, &expected, USB_REQUEST_RESTART);
            }
        }
    }
}

static void _usb_shutdown(void)
{
    /* The S31 USB DMA engine can outlive a CPU reset. Stop it before the
     * next image reuses the RX memory, including on ordinary restarts. */
    atomic_store(&s_shutdown, true);
    dcd_int_disable(0);
    usb_utmi_ll_reset_register();
    usb_utmi_ll_enable_bus_clock(false);
    if (atomic_load(&s_rom))
    {
        REG_SET_BIT(LP_SYSTEM_REG_SYS_CTRL_REG, LP_SYSTEM_REG_FORCE_DOWNLOAD_BOOT);
    }
}

void bsp_usb_restart_for_download(void)
{
    atomic_store(&s_rom, true);
    esp_restart();
}

void bsp_usb_console_ready(esp_err_t (*request)(bool download))
{
    s_request = request;
    atomic_store(&s_ready, true);
}

static void _usb_pump(void *arg)
{
    (void)arg;
    while (!atomic_load(&s_shutdown))
    {
        const usb_request_t request = atomic_load(&s_ready) ?
                                      atomic_exchange(&s_requested, USB_REQUEST_NONE) : USB_REQUEST_NONE;
        if (request != USB_REQUEST_NONE)
        {
            /* Complete the last control transfer before detaching. */
            vTaskDelay(pdMS_TO_TICKS(100));
            const bool download = request == USB_REQUEST_DOWNLOAD;
            if (s_request == NULL)
            {
                atomic_store(&s_rom, download);
                esp_restart();
            }
            else if (s_request(download) != ESP_OK)
            {
                LOG_W("USB restart refused, power action busy");
            }
        }
        if (!tud_cdc_n_connected(USB_CDC))
        {
            vTaskDelay(pdMS_TO_TICKS(30));
            continue;
        }
        taskENTER_CRITICAL(&s_lock);
        size_t count = sizeof(s_log) - s_head;
        if (count > s_length)
        {
            count = s_length;
        }
        taskEXIT_CRITICAL(&s_lock);
        if (count != 0)
        {
            size_t sent = tinyusb_cdcacm_write_queue(USB_CDC, s_log + s_head, count);
            if (sent)
            {
                (void)tinyusb_cdcacm_write_flush(USB_CDC, 0);
                taskENTER_CRITICAL(&s_lock);
                s_head = (s_head + sent) % sizeof(s_log);
                s_length -= sent;
                taskEXIT_CRITICAL(&s_lock);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(count ? 2 : 15));
    }
    vTaskDelete(NULL);
}

esp_err_t bsp_usb_console_start(void)
{
    const tinyusb_config_t config = TINYUSB_DEFAULT_CONFIG();
    esp_err_t result = tinyusb_driver_install(&config);
    if (result != ESP_OK)
    {
        return result;
    }
    const tinyusb_config_cdcacm_t cdc =
    {
        .cdc_port = USB_CDC,
        .callback_rx = _usb_rx,
        .callback_line_state_changed = _usb_line,
    };
    result = tinyusb_cdcacm_init(&cdc);
    if (result != ESP_OK)
    {
        (void)tinyusb_driver_uninstall();
        return result;
    }
    result = esp_register_shutdown_handler(_usb_shutdown);
    if (result == ESP_OK)
    {
        if (xTaskCreatePinnedToCore(_usb_pump, "usb_console", 4096, NULL, 4,
                                    NULL, 0) == pdPASS)
        {
            atomic_store(&s_previous, esp_log_set_vprintf(_usb_log));
            return ESP_OK;
        }
        (void)esp_unregister_shutdown_handler(_usb_shutdown);
        result = ESP_ERR_NO_MEM;
    }
    (void)tinyusb_cdcacm_deinit(USB_CDC);
    (void)tinyusb_driver_uninstall();
    return result;
}
