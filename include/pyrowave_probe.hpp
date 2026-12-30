// ps5-native-app-boilerplate / ProsperoLight - PyroWave presentation experiment (#189).
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>

namespace prosperolight::pyrowave::probe
{
enum class Mode
{
    Off,
#if PROSPEROLIGHT_LSFG
    Lsfg,
    Hold,
    Control,
#else
    Control,
    Hold,
#endif
    Redraw,
    Shadow,
    Predict,
};

// Resolve the saved PC preference once before starting the video callbacks.
inline Mode selected = Mode::Off;
inline unsigned flow_percent = 100;

constexpr Mode resolve(unsigned video)
{
    switch (video)
    {
    case 1:
        return Mode::Hold;
    case 2:
        return Mode::Predict;
    case 3:
    case 4:
#if PROSPEROLIGHT_LSFG
        return Mode::Lsfg;
#else
        return Mode::Hold;
#endif
    case 5: // Retired Control preference.
        return Mode::Off;
    case 6:
        return Mode::Redraw;
    case 7:
        return Mode::Shadow;
    default:
        return Mode::Off;
    }
}

inline void select(unsigned preference, bool automated)
{
    selected = automated ? Mode::Off : resolve(preference);
    flow_percent = preference == 3 ? 50 : 100;
}

constexpr bool eligible(unsigned fps, unsigned pacing, bool vsync)
{
    return fps == 60 && pacing == 1 && vsync;
}

constexpr bool source_composition([[maybe_unused]] Mode mode)
{
#if PROSPEROLIGHT_LSFG
    return mode == Mode::Lsfg;
#else
    return false;
#endif
}

// The motion estimators for Shadow and Predict consume 8-bit luma.
// Check the negotiated surface again after applying game overrides.
constexpr bool shared_input(unsigned width, unsigned height, unsigned out_width,
                            unsigned out_height, bool ten_bit, bool chroma444,
                            Mode mode = Mode::Off)
{
#if PROSPEROLIGHT_UPSCALE && PROSPEROLIGHT_LSFG
    if (out_width == 3840 && out_height == 2160)
        return width == 1920 && height == 1080 && !chroma444 &&
               (mode == Mode::Control || source_composition(mode) || mode == Mode::Hold);
#endif
    return width == 1920 && height == 1080 && width == out_width && height == out_height &&
           !chroma444 &&
           (!ten_bit || mode == Mode::Control || mode == Mode::Hold || mode == Mode::Redraw
#if PROSPEROLIGHT_LSFG
            || mode == Mode::Lsfg
#endif
           );
}

constexpr bool estimates_motion(Mode mode)
{
    return mode == Mode::Shadow || mode == Mode::Predict;
}

constexpr bool high_refresh(Mode mode)
{
#if PROSPEROLIGHT_LSFG
    if (mode == Mode::Lsfg)
        return true;
#endif
    return mode == Mode::Hold || mode == Mode::Redraw || estimates_motion(mode);
}

// A local stick release can precede the matching host response by several
// frames. Pass only a veto deadline between threads. Never synthesize input
// or assume a game-specific mapping from stick position to camera velocity.
inline std::atomic<uint64_t> veto_until_us{0};

struct StickGuard
{
    int16_t x{}, y{};

    void observe(int16_t next_x, int16_t next_y, uint64_t now)
    {
        const int64_t strength = int64_t(next_x) * next_x + int64_t(next_y) * next_y;
        const bool released = strength <= 6000 * 6000;
        const bool strong = strength >= 15000 * 15000;
        const bool reversed = strong && int64_t(x) * next_x + int64_t(y) * next_y < 0;
        if ((x || y) && (released || reversed))
            veto_until_us.store(now + 50000, std::memory_order_relaxed);
        if (strong || released)
        {
            x = strong ? next_x : 0;
            y = strong ? next_y : 0;
        }
    }
};

inline bool input_veto(uint64_t now)
{
    return now < veto_until_us.load(std::memory_order_relaxed);
}
} // namespace prosperolight::pyrowave::probe
