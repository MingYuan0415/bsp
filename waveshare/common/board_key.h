#ifndef __BOARD_KEY_H__
#define __BOARD_KEY_H__

#include "freertos/FreeRTOS.h"
#include "bsp_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_INPUT_DEBOUNCE_SAMPLES      (3U)
#define BOARD_INPUT_LONG_PRESS_MS         (1000U)

typedef struct board_key_state
{
    bool initialized;
    bool stable_active;
    bool candidate_active;
    bool event_sequence_started;
    bool long_press_sent;
    bool interrupted;
    uint8_t candidate_samples;
    TickType_t pressed_at;
} board_key_state_t;

/** A gap hides both edges. Require a debounced release before rearming,
 * retaining only the obligation to pair a previously delivered DOWN. */
static inline void board_key_interrupt(board_key_state_t *state)
{
    state->initialized = true;
    state->stable_active = true;
    state->interrupted = true;
    state->candidate_samples = 0;
}

/** Ignore keys held at startup or resume until the first stable release. */
static inline void board_key_sample(board_key_state_t *state,
                                    bsp_key_t key,
                                    bool active,
                                    TickType_t now,
                                    void (*notify)(bsp_key_t, bsp_key_event_t))
{
    if (!state->initialized)
    {
        state->initialized = true;
        state->stable_active = active;
        state->candidate_active = active;
        state->pressed_at = now;
        state->event_sequence_started = false;
    }
    else
    {
        if (active != state->candidate_active)
        {
            state->candidate_active = active;
            state->candidate_samples = 1;
        }
        else if (state->candidate_samples < BOARD_INPUT_DEBOUNCE_SAMPLES)
        {
            state->candidate_samples++;
        }

        if (state->candidate_samples >= BOARD_INPUT_DEBOUNCE_SAMPLES &&
                state->stable_active != state->candidate_active)
        {
            state->stable_active = state->candidate_active;
            if (state->stable_active)
            {
                state->interrupted = false;
                state->pressed_at = now;
                state->event_sequence_started = true;
                state->long_press_sent = false;
                notify(key, BSP_KEY_EVENT_DOWN);
            }
            else if (state->event_sequence_started)
            {
                notify(key, BSP_KEY_EVENT_UP);
                if (!state->interrupted && !state->long_press_sent)
                {
                    notify(key, BSP_KEY_EVENT_CLICK);
                }
                state->event_sequence_started = false;
            }
        }

        if (active && state->stable_active && state->event_sequence_started &&
                !state->interrupted &&
                !state->long_press_sent &&
                (now - state->pressed_at) >=
                pdMS_TO_TICKS(BOARD_INPUT_LONG_PRESS_MS))
        {
            state->long_press_sent = true;
            notify(key, BSP_KEY_EVENT_LONG_PRESS);
        }
    }
}

#ifdef __cplusplus
}
#endif

#endif /* __BOARD_KEY_H__ */
