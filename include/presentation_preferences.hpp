/*
 * ps5-native-app-boilerplate - Persistent presentation and endpoint policies.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <cstdio>
#include "app_storage.hpp"
namespace moonlight
{
// Independent storage avoids changing legacy codec/host configuration layouts.
inline unsigned presentation_mode()
{
    unsigned char bytes[5]{};
    FILE *file = std::fopen(storage::setting_file("prosperolight-presentation.bin").c_str(), "rb");
    if (!file)
        return 0;
    const bool valid = std::fread(bytes, 1, sizeof(bytes), file) == sizeof(bytes) &&
                       bytes[0] == 'P' && bytes[1] == 'L' && bytes[2] == 'V' && bytes[3] == 1 &&
                       bytes[4] <= 2;
    std::fclose(file);
    return valid ? bytes[4] : 0;
}
inline bool save_presentation_mode(unsigned mode)
{
    if (mode > 2)
        return false;
    const auto destination = storage::setting_file("prosperolight-presentation.bin");
    const auto temporary = destination + ".tmp";
    FILE *file = std::fopen(temporary.c_str(), "wb");
    if (!file)
        return false;
    const unsigned char bytes[] = {'P', 'L', 'V', 1, static_cast<unsigned char>(mode)};
    const bool written = std::fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes);
    const int closed = std::fclose(file);
    if (!written || closed || std::rename(temporary.c_str(), destination.c_str()) != 0)
    {
        std::remove(temporary.c_str());
        return false;
    }
    return true;
}
// Separate versioned preference: existing Unpaced/Paced/Paced+VRR data remains
// byte-for-byte compatible. Default is Balanced, 0=Low Latency, 2=Smooth.
inline unsigned vrr_profile()
{
    unsigned char bytes[5]{};
    FILE *file = std::fopen(storage::setting_file("prosperolight-vrr-profile.bin").c_str(), "rb");
    if (!file)
        return 1;
    const bool valid = std::fread(bytes, 1, sizeof(bytes), file) == sizeof(bytes) &&
                       bytes[0] == 'P' && bytes[1] == 'L' && bytes[2] == 'V' && bytes[3] == 2 &&
                       bytes[4] <= 2;
    std::fclose(file);
    return valid ? bytes[4] : 1;
}
inline bool save_vrr_profile(unsigned profile)
{
    if (profile > 2)
        return false;
    const auto destination = storage::setting_file("prosperolight-vrr-profile.bin");
    const auto temporary = destination + ".tmp";
    FILE *file = std::fopen(temporary.c_str(), "wb");
    if (!file)
        return false;
    const unsigned char bytes[] = {'P', 'L', 'V', 2, static_cast<unsigned char>(profile)};
    const bool written = std::fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes);
    const int closed = std::fclose(file);
    if (!written || closed || std::rename(temporary.c_str(), destination.c_str()) != 0)
    {
        std::remove(temporary.c_str());
        return false;
    }
    return true;
}
// Paced+VRR switches (issue #93), one bit each, in their own file so older
// builds ignore them. Immediate flips are On by default; the others Off.
enum VrrOption : unsigned
{
    // PyroWave: repeat the picture on screen by flipping its buffer again
    // instead of rendering the retained planes into a new image.
    kVrrOptionReflipRepeats = 1u << 0,
    // Repeat only to keep the display above its VRR minimum, never just
    // because a frame came late by more than the grace.
    kVrrOptionRepeatNearFloor = 1u << 1,
    // Ask the PC for its VRR mode (clientVrrRequested) with Paced+VRR when the
    // host's own VRR preference is left at its default.
    kVrrOptionRequestHostVrr = 1u << 2,
    // PyroWave: flip at once (HSYNC) while the display is known to be idle.
    // A vblank-latched flip on an idle VRR display waits for its own refresh,
    // which turned steady 60 FPS into 8/34 ms scanout pairs.
    kVrrOptionImmediateFlips = 1u << 3,
    // Up to 60 FPS, use VRR at 59.94 Hz instead of 119.88 Hz. A TV with 4K60 and
    // 1440p120 but no 4K120 is sent 1440p at 119.88 Hz, and VideoOut still
    // reports 3840x2160, so the app cannot find this out by itself.
    kVrrOptionStandardRate = 1u << 4,
    kVrrOptionsMask = (1u << 5) - 1,
    kVrrOptionsDefault = kVrrOptionImmediateFlips,
};
inline unsigned vrr_options()
{
    unsigned char bytes[5]{};
    FILE *file = std::fopen(storage::setting_file("prosperolight-vrr-options.bin").c_str(), "rb");
    if (!file)
        return kVrrOptionsDefault;
    const bool valid = std::fread(bytes, 1, sizeof(bytes), file) == sizeof(bytes) &&
                       bytes[0] == 'P' && bytes[1] == 'L' && bytes[2] == 'V' &&
                       (bytes[3] == 3 || bytes[3] == 4);
    std::fclose(file);
    if (!valid)
        return kVrrOptionsDefault;
    // Version 3 predates immediate flips becoming the default: turn them on.
    return (bytes[4] & kVrrOptionsMask) | (bytes[3] == 3 ? kVrrOptionImmediateFlips : 0u);
}
inline bool vrr_option(unsigned option)
{
    return (vrr_options() & option) != 0;
}
// Whether Paced+VRR asks VideoOut for 119.88 Hz. Both presenters use this.
inline bool vrr_wants_high_refresh(unsigned fps, unsigned options)
{
    return fps > 60 || (options & kVrrOptionStandardRate) == 0;
}
inline bool save_vrr_options(unsigned options)
{
    if (options & ~unsigned(kVrrOptionsMask))
        return false;
    const auto destination = storage::setting_file("prosperolight-vrr-options.bin");
    const auto temporary = destination + ".tmp";
    FILE *file = std::fopen(temporary.c_str(), "wb");
    if (!file)
        return false;
    const unsigned char bytes[] = {'P', 'L', 'V', 4, static_cast<unsigned char>(options)};
    const bool written = std::fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes);
    const int closed = std::fclose(file);
    if (!written || closed || std::rename(temporary.c_str(), destination.c_str()) != 0)
    {
        std::remove(temporary.c_str());
        return false;
    }
    return true;
}
} // namespace moonlight
