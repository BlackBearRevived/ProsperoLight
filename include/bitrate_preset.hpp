/*
 * ps5-native-app-boilerplate - PyroWave bitrate presets: picture quality or latency.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A PyroWave frame can only be decoded once all of it has arrived, and the PS5's network
 * port is gigabit: at 4K120 that takes far longer than decoding, so the bitrate decides
 * the latency. docs/PERFORMANCE_GUIDE.md has the resulting values.
 */
#pragma once
#include "moonlight_config.hpp"
#include "moonlight_stream.hpp"
#include <algorithm>
#include <cstdint>

namespace moonlight::bitrate_preset
{
// Saved in the client preferences: the numbers stay as they are.
enum Preset : unsigned char
{
    Custom, // the bitrate the player set
    LowLatency,
    Balanced,
    BestQuality,
    Count
};

/* The Mbps a preset stands for with these stream settings; 0 when it has no say: Custom,
 * or another codec than PyroWave. */
constexpr unsigned mbps(unsigned preset, const moonlight_stream_options_t &options)
{
    if (preset == Custom || preset >= Count ||
        options.video_codec != MOONLIGHT_VIDEO_CODEC_PYROWAVE)
        return 0;
    // Balanced, in thousandths of a bit per pixel (8-bit 4:2:0). Smaller pictures are
    // enlarged on the TV and have more detail in each pixel, so they get more.
    uint64_t pixels = 1920u * 1080u, density = 800;
    if (options.stream_resolution == MOONLIGHT_STREAM_RESOLUTION_2160P)
        pixels = 3840u * 2160u, density = 500;
    else if (options.stream_resolution == MOONLIGHT_STREAM_RESOLUTION_1440P)
        pixels = 2560u * 1440u, density = 650;
    else if (options.stream_resolution == MOONLIGHT_STREAM_RESOLUTION_720P)
        pixels = 1280u * 720u, density = 1000;
    const uint64_t depth = options.hdr_enabled ? 120 : 100; // percent
    const uint64_t chroma = options.chroma_sampling == MOONLIGHT_CHROMA_444 ? 140 : 100;
    const uint64_t thirds = preset == LowLatency ? 2 : preset == Balanced ? 3 : 6;
    // At 120 FPS 400 Mbps is under 3 ms on the wire, PCs with standard adapter settings
    // start to lose packets above 600, and 800 is the most that ran cleanly on gigabit.
    const uint64_t limit = preset == LowLatency ? 400 : preset == Balanced ? 600 : 800;
    constexpr uint64_t kStep = 10; // Mbps, as the slider
    constexpr uint64_t kScale = 1000ull * 100 * 100 * 3 * 1000000 * kStep;
    const uint64_t steps =
        (pixels * options.stream_fps * density * depth * chroma * thirds + kScale / 2) / kScale;
    return static_cast<unsigned>(std::clamp(steps * kStep, kStep, limit));
}

/* Milliseconds from a full-size frame's first bit to its last on a gigabit network. About
 * 83% of the setting goes out as video packets: 690 KB a frame for 800 Mbps at 120 FPS. */
constexpr double wire_ms(unsigned bitrate_mbps, unsigned fps)
{
    return fps ? bitrate_mbps * 0.83 / fps : 0.0;
}
} // namespace moonlight::bitrate_preset
