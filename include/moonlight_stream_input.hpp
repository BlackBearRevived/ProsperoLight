/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MOONLIGHT_STREAM_INPUT_HPP
#define MOONLIGHT_STREAM_INPUT_HPP

#include <math.h>
#include <stdint.h>
#include <stdlib.h>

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

/* What the right stick does in mouse mode, a setting in the stream menu:
 * scroll in small steps, scroll in whole wheel notches (for programs that
 * ignore a step smaller than a notch), or move the pointer like the left
 * stick, as Moonlight Qt does. */
enum moonlight_right_stick_mode
{
    MOONLIGHT_RIGHT_STICK_SMOOTH_SCROLL,
    MOONLIGHT_RIGHT_STICK_NOTCH_SCROLL,
    MOONLIGHT_RIGHT_STICK_POINTER,
    MOONLIGHT_RIGHT_STICK_MODE_COUNT,
};

/* A full push scrolls half a wheel notch (60 of a notch's 120 high-resolution
 * units) per 50 ms, 10 notches a second, in every direction; a full notch per
 * 50 ms ran away from the reader on a TV. */
#define MOONLIGHT_MOUSE_SCROLL_FULL_SPEED 60.0f
#define MOONLIGHT_MOUSE_SCROLL_NOTCH      120
/* Smooth scrolling goes out in fifths of a notch: still fine-grained, and at
 * most 50 wheel events a second on an axis instead of one every 8 ms. */
#define MOONLIGHT_MOUSE_SCROLL_SMOOTH_STEP 24
/* A push whose smaller axis is under half its larger one (within about 27
 * degrees of an axis) scrolls along the larger axis alone, so scrolling a
 * page down does not drift it sideways. */
#define MOONLIGHT_MOUSE_SCROLL_AXIS_LOCK 0.5f

/* Wheel units to scroll in 50 ms on each axis for a right stick at (x, y),
 * with up and right positive, as the wheel counts them. It uses the
 * pointer's curve and dead zone on how far the stick is pushed, capped at a
 * full push so a diagonal is no faster than straight up, and locks a push
 * near an axis to that axis. */
static inline void moonlight_stream_scroll_stick_speed(int16_t x, int16_t y, float *speed_x,
                                                       float *speed_y)
{
    float vx = (float)x / 32766.0f * 4.0f;
    float vy = (float)y / 32766.0f * 4.0f;
    float magnitude = sqrtf(vx * vx + vy * vy);

    *speed_x = 0.0f;
    *speed_y = 0.0f;
    if (magnitude > 4.0f)
        magnitude = 4.0f;
    const float curved = magnitude * magnitude * magnitude;
    if (curved <= 2.0f)
        return;
    const float speed = (curved - 2.0f) * (MOONLIGHT_MOUSE_SCROLL_FULL_SPEED / 62.0f);
    if (fabsf(vx) < MOONLIGHT_MOUSE_SCROLL_AXIS_LOCK * fabsf(vy))
        vx = 0.0f;
    else if (fabsf(vy) < MOONLIGHT_MOUSE_SCROLL_AXIS_LOCK * fabsf(vx))
        vy = 0.0f;
    const float length = sqrtf(vx * vx + vy * vy);
    *speed_x = vx / length * speed;
    *speed_y = vy / length * speed;
}

/* Wheel units to send on one axis after elapsed_us, a whole number of steps
 * of step units (MOONLIGHT_MOUSE_SCROLL_SMOOTH_STEP or a notch). The part
 * of a step not yet sent is kept in *remainder, counted in steps, and
 * dropped when the stick returns to rest. */
static inline int16_t moonlight_stream_scroll_axis_step(float speed, uint64_t elapsed_us,
                                                        float *remainder, int16_t step)
{
    const int16_t steps =
        moonlight_stream_mouse_axis_step(speed / (float)step, elapsed_us, remainder);
    return (int16_t)(steps * step);
}

/* The wheel units to send now for a right stick at (x, y) in the given mode,
 * up and right positive: none when the right stick moves the pointer. */
static inline void moonlight_stream_mouse_scroll_step(int mode, int16_t x, int16_t y,
                                                      uint64_t elapsed_us, float *remainder_x,
                                                      float *remainder_y, int16_t *amount_x,
                                                      int16_t *amount_y)
{
    float speed_x = 0.0f, speed_y = 0.0f;
    int16_t step = MOONLIGHT_MOUSE_SCROLL_SMOOTH_STEP;

    if (mode == MOONLIGHT_RIGHT_STICK_NOTCH_SCROLL)
        step = MOONLIGHT_MOUSE_SCROLL_NOTCH;
    if (mode != MOONLIGHT_RIGHT_STICK_POINTER)
        moonlight_stream_scroll_stick_speed(x, y, &speed_x, &speed_y);
    *amount_x = moonlight_stream_scroll_axis_step(speed_x, elapsed_us, remainder_x, step);
    *amount_y = moonlight_stream_scroll_axis_step(speed_y, elapsed_us, remainder_y, step);
}

/* The stick that moves the pointer, with y turned to point down the screen:
 * the left stick, or when the right stick also moves the pointer, whichever
 * of the two is pushed further. */
static inline void moonlight_stream_mouse_pointer_stick(int mode, int16_t left_x, int16_t left_y,
                                                        int16_t right_x, int16_t right_y,
                                                        int16_t *x, int16_t *y)
{
    int32_t left_strength = abs(left_x) + abs(left_y);
    int32_t right_strength = abs(right_x) + abs(right_y);

    if (mode == MOONLIGHT_RIGHT_STICK_POINTER && right_strength >= left_strength &&
        right_strength != 0)
    {
        *x = right_x;
        *y = (int16_t)-right_y;
    }
    else
    {
        *x = left_x;
        *y = (int16_t)-left_y;
    }
}

#endif
