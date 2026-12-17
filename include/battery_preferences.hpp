/*
 * ps5-native-app-boilerplate - Send battery to PC preference.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "app_storage.hpp"
#include <atomic>
#include <cstddef>
#include <cstdio>
namespace prosperolight
{
// What the last stream learned about the battery helper, for Settings: a
// failed helper grays the setting out with an explanation. Each stream with
// the setting on starts again from NotTried, so a helper that works again
// re-enables it.
enum class BatteryHelperState : int
{
    NotTried,
    Working,
    Failed,
};
inline std::atomic<BatteryHelperState> battery_helper_state{BatteryHelperState::NotTried};

// On unless the player turned it off, in its own file so the configuration
// layout is unchanged. Missing or invalid data gives the default.
inline bool battery_to_pc_decode(const unsigned char *bytes, size_t size)
{
    return !(size >= 5 && bytes[0] == 'P' && bytes[1] == 'L' && bytes[2] == 'B' && bytes[3] == 1 &&
             bytes[4] == 0);
}
inline bool battery_to_pc_enabled()
{
    unsigned char bytes[5]{};
    size_t size = 0;
    if (FILE *file = std::fopen(storage::setting_file("prosperolight-battery.bin").c_str(), "rb"))
    {
        size = std::fread(bytes, 1, sizeof(bytes), file);
        std::fclose(file);
    }
    return battery_to_pc_decode(bytes, size);
}
inline bool battery_to_pc_save(bool enabled)
{
    const auto path = storage::setting_file("prosperolight-battery.bin");
    const auto temporary = path + ".tmp";
    FILE *file = std::fopen(temporary.c_str(), "wb");
    if (!file)
        return false;
    const unsigned char bytes[] = {'P', 'L', 'B', 1, static_cast<unsigned char>(enabled)};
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
