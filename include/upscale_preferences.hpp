// ps5-native-app-boilerplate / ProsperoLight - Per-user spatial filter preferences.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if PROSPEROLIGHT_UPSCALE
#include "app_storage.hpp"
#include "pyrowave/video/upscale_profile.hpp"
#include <cstdio>
namespace prosperolight::upscaling
{
using Profile = UpscaleProfile;
inline constexpr const char *file = "prosperolight-upscaling.bin";
inline constexpr Profile::Filter choices[] = {Profile::Off,        Profile::Linear,
                                              Profile::Fsr,        Profile::Luma,
                                              Profile::Ls1Quality, Profile::Ls1Performance};
inline constexpr unsigned index(Profile::Filter filter)
{
    for (unsigned i = 0; i < std::size(choices); ++i)
        if (choices[i] == filter)
            return i;
    return 0;
}
inline Profile load()
{
    unsigned char b[9]{};
    auto *f = std::fopen(storage::setting_file(file).c_str(), "rb");
    if (!f)
        return {};
    auto n = std::fread(b, 1, sizeof(b), f);
    std::fclose(f);
    if (n != 8 || b[0] != 'P' || b[1] != 'L' || b[2] != 'U' || (b[3] != 1 && b[3] != 2) ||
        b[4] >= std::size(choices) - unsigned(b[3] == 1) || b[5] > 100 || b[6] > 1 || b[7] > 1)
        return {};
    // Version 1 started at Bilinear. Preserve all five saved choices.
    return {choices[b[4] + unsigned(b[3] == 1)], b[5], bool(b[6]), bool(b[7])};
}
// Set once per stream, before the presenter opens. Matching the PS5 display and
// automated Test Lab sessions leave the saved filter out without changing it.
inline bool session_blocked = false;
inline Profile session_profile()
{
    return session_blocked ? Profile{Profile::Off, 0, false} : load();
}
inline bool save(Profile p)
{
    if (p.sharpness > 100 || choices[index(p.filter)] != p.filter)
        return false;
    const unsigned char bytes[] = {'P',
                                   'L',
                                   'U',
                                   2,
                                   static_cast<unsigned char>(index(p.filter)),
                                   static_cast<unsigned char>(p.sharpness),
                                   p.deband,
                                   p.preview};
    const auto path = storage::setting_file(file), temp = path + ".tmp";
    auto *f = std::fopen(temp.c_str(), "wb");
    if (!f)
        return false;
    const bool written = std::fwrite(bytes, 1, sizeof(bytes), f) == sizeof(bytes);
    const int closed = std::fclose(f);
    if (!written || closed || std::rename(temp.c_str(), path.c_str()))
    {
        std::remove(temp.c_str());
        return false;
    }
    return true;
}
} // namespace prosperolight::upscaling
#endif
