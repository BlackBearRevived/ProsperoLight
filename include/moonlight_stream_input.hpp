/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MOONLIGHT_STREAM_INPUT_HPP
#define MOONLIGHT_STREAM_INPUT_HPP

#include <math.h>
#include <stdint.h>

#define MOONLIGHT_PS5_PAD_OPTIONS   UINT32_C(0x000008)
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

/* Touchpad + Options opens and closes the stream menu. */
static inline int moonlight_stream_menu_requested(uint32_t buttons)
{
    const uint32_t mask = MOONLIGHT_PS5_PAD_TOUCHPAD |
                          MOONLIGHT_PS5_PAD_OPTIONS;
    return (buttons & mask) == mask;
}

static inline int moonlight_stream_mouse_toggle_requested(uint32_t buttons)
{
    const uint32_t mask = MOONLIGHT_PS5_PAD_TOUCHPAD |
                          MOONLIGHT_PS5_PAD_SQUARE;
    return (buttons & mask) == mask;
}

/* Pixels the pointer moves in 50 ms on each axis for a stick at (x, y):
 * Moonlight's cubic curve with its dead zone of 2, applied to how far the
 * stick is pushed and not to each axis apart. Per axis, as Moonlight Qt does
 * it, the curve pulls every direction toward the nearest axis, so a circle
 * drawn with the stick comes out as a square, and diagonals ran at half
 * speed. A full push still moves 62 px per 50 ms in every direction. */
static inline void moonlight_stream_mouse_stick_speed(int16_t x, int16_t y, float *speed_x,
                                                      float *speed_y)
{
    const float vx = (float)x / 32766.0f * 4.0f;
    const float vy = (float)y / 32766.0f * 4.0f;
    const float magnitude = sqrtf(vx * vx + vy * vy);
    const float curved = magnitude * magnitude * magnitude;

    if (curved <= 2.0f)
    {
        *speed_x = 0.0f;
        *speed_y = 0.0f;
        return;
    }
    const float scale = (curved - 2.0f) / magnitude;
    *speed_x = vx * scale;
    *speed_y = vy * scale;
}

/* Whole pixels to move on one axis at speed (pixels per 50 ms) after
 * elapsed_us. The fraction left over is kept in *remainder for the next
 * step, so slow movements still add up to a pixel at 125 Hz. A long gap (a
 * stall, a first step) counts as 50 ms at most, so the pointer never
 * jumps. */
static inline int16_t moonlight_stream_mouse_axis_step(float speed, uint64_t elapsed_us,
                                                       float *remainder)
{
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

/* In mouse mode the right stick scrolls. A full push scrolls half a wheel
 * notch (60 of a notch's 120 high-resolution units) per 50 ms, 10 notches a
 * second; a full notch per 50 ms ran away from the reader on a TV. */
#define MOONLIGHT_MOUSE_SCROLL_FULL_SPEED 60.0f

/* Wheel units to scroll in 50 ms on each axis for a right stick at (x, y),
 * with up and right positive, as the wheel counts them. It uses the
 * pointer's curve and dead zone, so a light push scrolls slowly and
 * smoothly; moonlight_stream_mouse_axis_step turns it into whole units. */
static inline void moonlight_stream_scroll_stick_speed(int16_t x, int16_t y, float *speed_x,
                                                       float *speed_y)
{
    moonlight_stream_mouse_stick_speed(x, y, speed_x, speed_y);
    *speed_x *= MOONLIGHT_MOUSE_SCROLL_FULL_SPEED / 62.0f;
    *speed_y *= MOONLIGHT_MOUSE_SCROLL_FULL_SPEED / 62.0f;
}

#endif
