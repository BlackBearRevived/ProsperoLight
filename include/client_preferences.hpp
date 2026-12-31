/*
 * ps5-native-app-boilerplate - Client launch preferences without config ABI changes.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "app_storage.hpp"
#include "bitrate_preset.hpp"
#include <cstdio>
namespace prosperolight
{
struct ClientPreferences
{
    bool custom_fps = false;
    bool optimize = true;
    bool mute_host = true;
    bool show_statistics_at_start = false;
    // Configure Videodec2 at least at the level 01.000.090 used for the selected resolution
    // and frame rate, instead of only the level the host encoder writes in its SPS.
    bool decoder_level_for_fps = false;
    // Reserve at least four decoder pictures, as 01.000.090 did, instead of the stream's
    // minimum plus one.
    bool decoder_four_pictures = false;
    bool statistics_graphs = true;
    unsigned char graph_seconds = 5;
    // Ask about another bitrate after a stream that gave a reason to change it.
    bool bitrate_suggestions = true;
    // What sets PyroWave's bitrate (moonlight::bitrate_preset::Preset). Custom keeps the
    // saved one, as before there were presets.
    unsigned char bitrate_preset = moonlight::bitrate_preset::Custom;
};
inline ClientPreferences &client_preferences()
{
    static ClientPreferences value = []
    {
        ClientPreferences p;
        if (FILE *f = std::fopen(storage::setting_file("prosperolight-client.bin").c_str(), "rb"))
        {
            unsigned char b[7]{};
            if (std::fread(b, 1, 7, f) == 7 && b[0] == 'P' && b[1] == 'L' && b[2] == 'C' &&
                b[3] == 1 && b[4] <= 1 && b[5] <= 1 && b[6] <= 1)
            {
                // Optional trailing bytes are absent in older preferences.
                const bool statistics = std::fgetc(f) == 1;
                const bool level = std::fgetc(f) == 1;
                const bool pictures = std::fgetc(f) == 1;
                p = {b[4] != 0, b[5] != 0, b[6] != 0, statistics, level, pictures};
                // Only an explicit zero disables graphs. EOF keeps the default.
                p.statistics_graphs = std::fgetc(f) != 0;
                const int seconds = std::fgetc(f);
                if (seconds == 2 || seconds == 10)
                    p.graph_seconds = static_cast<unsigned char>(seconds);
                // On unless turned off, like the graphs.
                p.bitrate_suggestions = std::fgetc(f) != 0;
                const int preset = std::fgetc(f);
                if (preset > 0 && preset < moonlight::bitrate_preset::Count)
                    p.bitrate_preset = static_cast<unsigned char>(preset);
            }
            std::fclose(f);
        }
        return p;
    }();
    return value;
}
inline bool client_preferences_save(ClientPreferences p)
{
    const auto path = storage::setting_file("prosperolight-client.bin"), tmp = path + ".tmp";
    FILE *f = std::fopen(tmp.c_str(), "wb");
    if (!f)
        return false;
    const unsigned char b[] = {'P',
                               'L',
                               'C',
                               1,
                               static_cast<unsigned char>(p.custom_fps),
                               static_cast<unsigned char>(p.optimize),
                               static_cast<unsigned char>(p.mute_host),
                               static_cast<unsigned char>(p.show_statistics_at_start),
                               static_cast<unsigned char>(p.decoder_level_for_fps),
                               static_cast<unsigned char>(p.decoder_four_pictures),
                               static_cast<unsigned char>(p.statistics_graphs),
                               p.graph_seconds,
                               static_cast<unsigned char>(p.bitrate_suggestions),
                               p.bitrate_preset};
    const bool ok = std::fwrite(b, 1, sizeof(b), f) == sizeof(b);
    const int closed = std::fclose(f);
    if (!ok || closed || std::rename(tmp.c_str(), path.c_str()))
    {
        std::remove(tmp.c_str());
        return false;
    }
    client_preferences() = p;
    return true;
}
} // namespace prosperolight
