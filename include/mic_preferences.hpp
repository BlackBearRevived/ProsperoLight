/*
 * ps5-native-app-boilerplate - Microphone passthrough preferences.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "app_storage.hpp"
#include "ps5_mic.hpp"
#include <cstddef>
#include <cstdio>
namespace prosperolight
{
// Off until the player turns it on: nothing is captured otherwise. Kept in its own
// file so the configuration layout is unchanged. Missing or invalid data gives the
// defaults.
struct MicPreferences
{
    bool enabled = false;
    unsigned volume = mic::VolumeDefault; // percent, 0..mic::VolumeMax
};

inline MicPreferences mic_preferences_decode(const unsigned char *bytes, size_t size)
{
    MicPreferences preferences;
    if (size >= 6 && bytes[0] == 'P' && bytes[1] == 'L' && bytes[2] == 'M' && bytes[3] == 1 &&
        bytes[4] <= 1 && bytes[5] <= mic::VolumeMax)
    {
        preferences.enabled = bytes[4] == 1;
        preferences.volume = bytes[5];
    }
    return preferences;
}

inline MicPreferences mic_preferences()
{
    unsigned char bytes[6]{};
    size_t size = 0;
    if (FILE *file =
            std::fopen(storage::setting_file("prosperolight-microphone.bin").c_str(), "rb"))
    {
        size = std::fread(bytes, 1, sizeof(bytes), file);
        std::fclose(file);
    }
    return mic_preferences_decode(bytes, size);
}

inline bool mic_preferences_save(const MicPreferences &preferences)
{
    if (preferences.volume > mic::VolumeMax)
        return false;
    const auto path = storage::setting_file("prosperolight-microphone.bin");
    const auto temporary = path + ".tmp";
    FILE *file = std::fopen(temporary.c_str(), "wb");
    if (!file)
        return false;
    const unsigned char bytes[] = {'P',
                                   'L',
                                   'M',
                                   1,
                                   static_cast<unsigned char>(preferences.enabled),
                                   static_cast<unsigned char>(preferences.volume)};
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
