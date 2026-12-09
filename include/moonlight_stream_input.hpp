/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MOONLIGHT_STREAM_INPUT_HPP
#define MOONLIGHT_STREAM_INPUT_HPP

#include <stdint.h>

#define MOONLIGHT_PS5_PAD_L1        UINT32_C(0x000400)
#define MOONLIGHT_PS5_PAD_R1        UINT32_C(0x000800)
#define MOONLIGHT_PS5_PAD_TRIANGLE  UINT32_C(0x001000)
#define MOONLIGHT_PS5_PAD_SQUARE    UINT32_C(0x008000)
#define MOONLIGHT_PS5_PAD_TOUCHPAD  UINT32_C(0x100000)

/* Stick-driven mouse moves go out every 8 ms (125 Hz). Moonlight Qt and
 * Android send one every 50 ms, which steps visibly on a 60-120 Hz TV
 * (#127). The speed curve is still defined per 50 ms, as theirs is, and
 * scaled to the time that actually passed. */
#define MOONLIGHT_MOUSE_EMULATION_POLL_US      UINT64_C(8000)
#define MOONLIGHT_MOUSE_EMULATION_REFERENCE_US UINT64_C(50000)

static inline int moonlight_stream_disconnect_requested(uint32_t buttons)
{
    const uint32_t mask = MOONLIGHT_PS5_PAD_TOUCHPAD |
                          MOONLIGHT_PS5_PAD_L1;
    return (buttons & mask) == mask;
}

static inline int moonlight_stream_hud_toggle_requested(uint32_t buttons)
{
    const uint32_t mask = MOONLIGHT_PS5_PAD_TOUCHPAD |
                          MOONLIGHT_PS5_PAD_R1;
    return (buttons & mask) == mask;
}

static inline int moonlight_stream_keyboard_requested(uint32_t buttons)
{
    const uint32_t mask = MOONLIGHT_PS5_PAD_TOUCHPAD |
                          MOONLIGHT_PS5_PAD_TRIANGLE;
    return (buttons & mask) == mask;
}

static inline int moonlight_stream_mouse_toggle_requested(uint32_t buttons)
{
    const uint32_t mask = MOONLIGHT_PS5_PAD_TOUCHPAD |
                          MOONLIGHT_PS5_PAD_SQUARE;
    return (buttons & mask) == mask;
}

/* Pixels one stick axis moves the pointer in 50 ms: Moonlight's cubic curve
 * with its dead zone of 2, taken off both directions alike. (Moonlight Qt
 * adds it to negative values, so up and left ran faster.) */
static inline float moonlight_stream_mouse_axis_speed(int16_t axis)
{
    const float scaled = (float)axis / 32766.0f * 4.0f;
    const float delta = scaled * scaled * scaled;

    if (delta > 2.0f)
        return delta - 2.0f;
    if (delta < -2.0f)
        return delta + 2.0f;
    return 0.0f;
}

/* Whole pixels to move for one axis after elapsed_us. The fraction left over
 * is kept in *remainder for the next step, so slow movements still add up to
 * a pixel at 125 Hz. A long gap (a stall, a first step) counts as 50 ms at
 * most, so the pointer never jumps. */
static inline int16_t moonlight_stream_mouse_axis_step(int16_t axis, uint64_t elapsed_us,
                                                       float *remainder)
{
    const float speed = moonlight_stream_mouse_axis_speed(axis);

    if (speed == 0.0f)
    {
        *remainder = 0.0f;
        return 0;
    }
    if (elapsed_us > MOONLIGHT_MOUSE_EMULATION_REFERENCE_US)
        elapsed_us = MOONLIGHT_MOUSE_EMULATION_REFERENCE_US;
    float total =
        *remainder + speed * (float)elapsed_us / (float)MOONLIGHT_MOUSE_EMULATION_REFERENCE_US;
    if (total > 32767.0f)
        total = 32767.0f;
    else if (total < -32767.0f)
        total = -32767.0f;
    const int16_t whole = (int16_t)total;
    *remainder = total - (float)whole;
    return whole;
}

#endif
