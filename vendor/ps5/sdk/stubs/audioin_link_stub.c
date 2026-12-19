/*
 * ps5-native-app-boilerplate / ProsperoLight - Audio input link stub.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * These bodies are link-time declarations only. The native module writer
 * replaces them with public libSceAudioIn imports in the packaged executable.
 */

#include <stdint.h>

int32_t sceAudioInInit(void)
{
    return -1;
}

int32_t sceAudioInOpen(int32_t user_id, uint32_t type, uint32_t index, uint32_t frames,
                       uint32_t frequency, uint32_t format)
{
    (void)user_id;
    (void)type;
    (void)index;
    (void)frames;
    (void)frequency;
    (void)format;
    return -1;
}

int32_t sceAudioInInput(int32_t handle, void *samples)
{
    (void)handle;
    (void)samples;
    return -1;
}

int32_t sceAudioInClose(int32_t handle)
{
    (void)handle;
    return -1;
}
