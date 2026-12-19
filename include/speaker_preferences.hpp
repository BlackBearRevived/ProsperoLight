/*
 * ps5-native-app-boilerplate - DualSense speaker volume preference.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "app_storage.hpp"
#include "ps5_speaker.hpp"
#include <cstdio>
namespace prosperolight
{
// Percent of the host's speaker level, 0..speaker::VolumeMax, in its own file so the
// configuration layout is unchanged. Missing or invalid data gives the default.
inline unsigned speaker_volume_decode(const unsigned char *bytes, size_t size)
{
    return size >= 5 && bytes[0] == 'P' && bytes[1] == 'L' && bytes[2] == 'D' && bytes[3] == 1 &&
                   bytes[4] <= speaker::VolumeMax
               ? bytes[4]
               : speaker::VolumeDefault;
}
inline unsigned speaker_volume()
{
    unsigned char bytes[5]{};
    size_t size = 0;
    if (FILE *file = std::fopen(storage::setting_file("prosperolight-speaker.bin").c_str(), "rb"))
    {
        size = std::fread(bytes, 1, sizeof(bytes), file);
        std::fclose(file);
    }
    return speaker_volume_decode(bytes, size);
}
inline bool speaker_volume_save(unsigned percent)
{
    if (percent > speaker::VolumeMax)
        return false;
    const auto path = storage::setting_file("prosperolight-speaker.bin");
    const auto temporary = path + ".tmp";
    FILE *file = std::fopen(temporary.c_str(), "wb");
    if (!file)
        return false;
    const unsigned char bytes[] = {'P', 'L', 'D', 1, static_cast<unsigned char>(percent)};
    const bool written = std::fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes);
    const int closed = std::fclose(file);
    if (!written || closed || std::rename(temporary.c_str(), path.c_str()) != 0)
    {
        std::remove(temporary.c_str());
        return false;
    }
    return true;
}
} // namespace prosperolight
