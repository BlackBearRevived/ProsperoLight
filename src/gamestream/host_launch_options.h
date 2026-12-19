/*
 * ps5-native-app-boilerplate - Optional Moonlight host launch extensions.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>
typedef struct gs_host_options
{
    bool extensions;
    int vrr;             // -1: omit, 0: off, 1: on
    int virtual_display; // -1: omit, 0: physical, 1: virtual
    unsigned scale;
    uint16_t playstation_mask;
    bool match_ps5_display;
    int fractional_refresh; // 0: auto, 1: always, 2: never
    int output_width;
    int output_height;
    int output_millihz;
    bool output_hdr;
} gs_host_options_t;

typedef struct gs_host_mode
{
    int width;
    int height;
    int fps; // NVHTTP wire value: Hz below 1000, otherwise millihertz
    bool hdr;
    bool matched;
} gs_host_mode_t;

static inline bool gs_virtual_display_requested(bool extensions, bool manual_virtual, bool match,
                                                unsigned capabilities)
{
    return match ? (capabilities & 1u) != 0 : extensions && manual_virtual;
}

static inline gs_host_mode_t gs_host_mode_for_launch(const gs_host_options_t *options,
                                                     unsigned capabilities, bool nvidia, int width,
                                                     int height, int fps, bool ten_bit)
{
    gs_host_mode_t mode = {width, height, fps, ten_bit, false};
    if (options && options->match_ps5_display)
    {
        mode.matched = true;
        if (options->output_width > 0 && options->output_height > 0)
        {
            mode.width = options->output_width;
            mode.height = options->output_height;
        }
        mode.hdr = ten_bit && options->output_hdr;
        // Apollo and Vibepollo advertise VirtualDisplayCapable. Sunshine's appversion
        // identifies the emulated protocol, so don't infer fractional support from it.
        const bool fractional = options->fractional_refresh == 1 ||
                                (options->fractional_refresh == 0 && (capabilities & 1u));
        const int rate = options->output_millihz;
        if (rate >= 1000 && rate <= 240000)
            mode.fps = fractional && rate % 1000 ? rate : (rate + 500) / 1000;
    }
    if (nvidia && mode.fps > 60)
    {
        mode.fps = 0;
        mode.matched = false;
    }
    return mode;
}

static inline void gs_host_query(char *out, size_t capacity, const gs_host_options_t *options,
                                 unsigned gamepad_mask)
{
    if (!capacity)
        return;
    out[0] = 0;
    if (!options || !options->extensions)
        return;
    char vrr[40] = {0}, display[40] = {0}, scale[40] = {0};
    if (options->vrr == 0 || options->vrr == 1)
        snprintf(vrr, sizeof(vrr), "&clientVrrRequested=%d", options->vrr);
    if (options->virtual_display == 0 || options->virtual_display == 1)
        snprintf(display, sizeof(display), "&virtualDisplay=%d", options->virtual_display);
    if (options->scale >= 50 && options->scale < 100)
        snprintf(scale, sizeof(scale), "&scaleFactor=%u", options->scale);
    snprintf(out, capacity, "&psmap=%u%s%s%s",
             (unsigned)options->playstation_mask & gamepad_mask & 0xffffu, vrr, display, scale);
}

static inline void gs_launch_query(char *out, size_t capacity, const gs_host_options_t *options,
                                   unsigned capabilities, unsigned gamepad_mask)
{
    if (!options || !options->match_ps5_display)
    {
        gs_host_query(out, capacity, options, gamepad_mask);
        return;
    }
    // Matching owns the requested size. Don't let a saved scale shrink it, or
    // opt into unrelated controller/VRR extensions just to request a display.
    if (!options->extensions)
    {
        snprintf(out, capacity, "%s", capabilities & 1u ? "&virtualDisplay=1" : "");
        return;
    }
    gs_host_options_t matched = *options;
    matched.scale = 100;
    matched.virtual_display = capabilities & 1u ? 1 : -1;
    gs_host_query(out, capacity, &matched, gamepad_mask);
}
