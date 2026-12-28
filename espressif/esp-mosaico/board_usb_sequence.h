#ifndef __BOARD_USB_SEQUENCE_H__
#define __BOARD_USB_SEQUENCE_H__

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Line-state history owned by the CDC callback. */
typedef struct board_usb_sequence
{
    uint8_t line;
    uint8_t armed;
    uint8_t matched;
    int64_t since_us;
} board_usb_sequence_t;

/** @brief Match a deliberate application restart across CDC packet boundaries. */
static inline bool board_usb_restart_feed(board_usb_sequence_t *state, uint8_t byte)
{
    static const uint8_t command[] = "\x1bMT-RESTART\n";
    if (byte == command[state->matched])
    {
        if (++state->matched == sizeof(command) - 1U)
        {
            state->matched = 0;
            return true;
        }
    }
    else
    {
        state->matched = byte == command[0] ? 1U : 0U;
    }
    return false;
}

/**
 * @brief Detect opposing DTR and RTS pulses used by esptool for ROM entry.
 * @param state Per-interface CDC state.
 * @param dtr CDC data terminal ready.
 * @param rts CDC request to send.
 * @param now_us Monotonic timestamp in microseconds.
 * @return True once on completion of a download sequence.
 */
static inline bool board_usb_sequence_feed(board_usb_sequence_t *state, bool dtr,
        bool rts, int64_t now_us)
{
    const uint8_t line = (dtr ? 1U : 0U) | (rts ? 2U : 0U);
    if (line != 0U && line == state->line)
    {
        return false;
    }
    state->line = line;
    if (line == 0U)
    {
        state->armed = 0;
        state->matched = 0;
    }
    else if (line != 3U)
    {
        const int64_t elapsed = now_us - state->since_us;
        if (state->armed && state->armed != line && elapsed >= 40000 && elapsed <= 1500000)
        {
            state->armed = 0;
            return true;
        }
        state->armed = line;
        state->since_us = now_us;
    }
    return false;
}

#ifdef __cplusplus
}
#endif
#endif /* __BOARD_USB_SEQUENCE_H__ */
