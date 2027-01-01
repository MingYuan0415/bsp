#define DBG_TAG "mosaico_usb"
#include "mt_log.h"

#include "board_usb_log.h"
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

#define USB_OPEN_SETTLE_US 100000
#define USB_CDC TINYUSB_CDC_ACM_0

static portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
static board_usb_log_t s_log;
static TaskHandle_t s_reporter;
static int64_t s_drain_after_us;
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
static _Atomic(TaskHandle_t) s_task;
static esp_err_t (*s_request)(bool download);
static _Atomic(vprintf_like_t) s_previous;

static void _usb_notify(void)
{
    const TaskHandle_t task = atomic_load(&s_task);
    if (task != NULL)
    {
        xTaskNotifyGive(task);
    }
}

/* Preserve the beginning of boot even when Windows or usbipd is still
 * enumerating. Producers never wait for the host or call the CDC stack. */
static int _usb_log(const char *format, va_list args)
{
    char bytes[BOARD_USB_LOG_CHUNK];
    va_list copy;
    va_copy(copy, args);
    const int length = vsnprintf(bytes, sizeof(bytes), format, copy);
    va_end(copy);
    if (length > 0)
    {
        const size_t count = (size_t)length < sizeof(bytes) ? (size_t)length : sizeof(bytes) - 1U;
        const TaskHandle_t caller = xTaskGetCurrentTaskHandle();
        taskENTER_CRITICAL(&s_lock);
        const bool report = s_reporter != NULL && caller == s_reporter;
        (void)board_usb_log_append(&s_log, bytes, count, report);
        if (report)
        {
            s_reporter = NULL;
        }
        taskEXIT_CRITICAL(&s_lock);
    }
    vprintf_like_t previous = atomic_load(&s_previous);
    return previous ? previous(format, args) : length;
}

/* TinyUSB dispatches bus events and CDC input on the same task. A new
 * connection cannot finish a command or a pulse sequence from an old one. */
static void _usb_event(tinyusb_event_t *event, void *arg)
{
    (void)arg;
    if (event->id == TINYUSB_EVENT_ATTACHED || event->id == TINYUSB_EVENT_DETACHED ||
            event->id == TINYUSB_EVENT_SUSPENDED || event->id == TINYUSB_EVENT_RESUMED)
    {
        s_sequence = (board_usb_sequence_t)
        {
            0
        };
        _usb_notify();
    }
}

static void _usb_line(int itf, cdcacm_event_t *event)
{
    (void)itf;
    if (atomic_load(&s_shutdown))
    {
        return;
    }
    const cdcacm_event_line_state_changed_data_t line = event->line_state_changed_data;
    const int64_t now = esp_timer_get_time();
    /* Serial clients can flush their input queue immediately after open. */
    taskENTER_CRITICAL(&s_lock);
    s_drain_after_us = now + USB_OPEN_SETTLE_US;
    taskEXIT_CRITICAL(&s_lock);
    if (board_usb_sequence_feed(&s_sequence, line.dtr, line.rts, now))
    {
        atomic_store(&s_requested, USB_REQUEST_DOWNLOAD);
    }
    _usb_notify();
}

static void _usb_rx(int itf, cdcacm_event_t *event)
{
    (void)event;
    uint8_t data[64];
    size_t size = 0;
    while (!atomic_load(&s_shutdown) &&
            tinyusb_cdcacm_read(itf, data, sizeof(data), &size) == ESP_OK && size != 0)
    {
        for (size_t i = 0; i < size; ++i)
        {
            if (board_usb_restart_feed(&s_sequence, data[i]))
            {
                int expected = USB_REQUEST_NONE;
                atomic_compare_exchange_strong(&s_requested, &expected, USB_REQUEST_RESTART);
                _usb_notify();
            }
        }
    }
}

static void _usb_shutdown(void)
{
    /* The S31 USB DMA engine can outlive a CPU reset. Stop it before the
     * next image reuses the RX memory, including on ordinary restarts. */
    if (atomic_exchange(&s_shutdown, true))
    {
        return;
    }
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

bool bsp_usb_bus_active(void)
{
    /* DTR can be low while the host still owns an active CDC interface. */
    return tud_inited() && tud_ready();
}

void bsp_usb_console_ready(esp_err_t (*request)(bool download))
{
    /* The next log from the boot task carries the runtime outcome. Other
     * tasks cannot spend its reserved bytes between here and that log. */
    const TaskHandle_t caller = xTaskGetCurrentTaskHandle();
    taskENTER_CRITICAL(&s_lock);
    s_reporter = caller;
    taskEXIT_CRITICAL(&s_lock);
    s_request = request;
    atomic_store(&s_ready, true);
    _usb_notify();
}

static void _usb_pump(void *arg)
{
    (void)arg;
    atomic_store(&s_task, xTaskGetCurrentTaskHandle());
    while (!atomic_load(&s_shutdown))
    {
        const usb_request_t request = atomic_load(&s_ready) ?
                                      atomic_exchange(&s_requested, USB_REQUEST_NONE) : USB_REQUEST_NONE;
        if (request != USB_REQUEST_NONE)
        {
            /* Complete the last control transfer before detaching. */
            vTaskDelay(pdMS_TO_TICKS(100));
            if (atomic_load(&s_shutdown))
            {
                break;
            }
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
            continue;
        }
        if (!tud_cdc_n_connected(USB_CDC))
        {
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            continue;
        }
        const uint8_t *data = NULL;
        const int64_t now = esp_timer_get_time();
        taskENTER_CRITICAL(&s_lock);
        const size_t count = now >= s_drain_after_us ? board_usb_log_peek(&s_log, &data) : 0;
        taskEXIT_CRITICAL(&s_lock);
        if (count != 0 && !atomic_load(&s_shutdown))
        {
            const size_t sent = tinyusb_cdcacm_write_queue(USB_CDC, data, count);
            if (sent && !atomic_load(&s_shutdown))
            {
                (void)tinyusb_cdcacm_write_flush(USB_CDC, 0);
                taskENTER_CRITICAL(&s_lock);
                board_usb_log_consume(&s_log, sent);
                taskEXIT_CRITICAL(&s_lock);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(count ? 2 : 15));
    }
    atomic_store(&s_task, NULL);
    vTaskDelete(NULL);
}

esp_err_t bsp_usb_console_start(void)
{
    /* Install the DCD interrupt on the same core as the console pump and
     * the runtime power worker that detaches USB for restart. */
    tinyusb_config_t config = TINYUSB_DEFAULT_CONFIG(_usb_event);
    config.task.xCoreID = 0;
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
