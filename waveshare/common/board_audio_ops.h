#pragma once

#include "bsp_audio.h"

static uint8_t _audio_get_volume(void)
{
    uint8_t volume = 0;
    (void)bsp_audio_get_volume(&volume);
    return volume;
}

static bool _audio_get_mute(void)
{
    bool muted = false;
    (void)bsp_audio_get_mute(&muted);
    return muted;
}

static const bsp_audio_ops_t s_audio_ops =
{
    .is_available = bsp_audio_is_available,
    .configure = bsp_audio_configure,
    .start = bsp_audio_start,
    .stop = bsp_audio_stop,
    .write = bsp_audio_write,
    .read = bsp_audio_read,
    .set_volume = bsp_audio_set_volume,
    .get_volume = _audio_get_volume,
    .set_mute = bsp_audio_set_mute,
    .get_mute = _audio_get_mute,
    .set_pa = bsp_audio_set_pa,
};
