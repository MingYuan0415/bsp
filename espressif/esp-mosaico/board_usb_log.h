#ifndef __BOARD_USB_LOG_H__
#define __BOARD_USB_LOG_H__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define BOARD_USB_LOG_CAPACITY (16U * 1024U)
#define BOARD_USB_LOG_CHUNK 384U

/** @brief Single-consumer CDC buffer. The caller serializes access. */
typedef struct board_usb_log
{
    uint8_t bytes[BOARD_USB_LOG_CAPACITY];
    size_t head;
    size_t length;
} board_usb_log_t;

/** @brief Keep one chunk for the boot result even if the host opens late. */
static inline bool board_usb_log_append(board_usb_log_t *log, const void *data,
                                        size_t size, bool priority)
{
    const size_t reserve = priority ? 0U : BOARD_USB_LOG_CHUNK;
    if (size > BOARD_USB_LOG_CHUNK || size + reserve > sizeof(log->bytes) - log->length)
    {
        return false;
    }
    const size_t tail = (log->head + log->length) % sizeof(log->bytes);
    size_t first = sizeof(log->bytes) - tail;
    if (first > size)
    {
        first = size;
    }
    memcpy(log->bytes + tail, data, first);
    memcpy(log->bytes, (const uint8_t *)data + first, size - first);
    log->length += size;
    return true;
}

/** @brief Return the contiguous prefix. Appending preserves it until consumed. */
static inline size_t board_usb_log_peek(const board_usb_log_t *log, const uint8_t **data)
{
    *data = log->bytes + log->head;
    const size_t first = sizeof(log->bytes) - log->head;
    return first < log->length ? first : log->length;
}

/** @brief Advance by the bytes accepted from the last peek. */
static inline void board_usb_log_consume(board_usb_log_t *log, size_t size)
{
    log->head = (log->head + size) % sizeof(log->bytes);
    log->length -= size;
}

#endif /* __BOARD_USB_LOG_H__ */
