/*
 * ps5-native-app-boilerplate - Per-PC session preferences.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "client_preferences.hpp"
#include "host_quit_preferences.hpp"
#include "idle_disconnect.hpp"
#include "moonlight_config.hpp"
#include "stream_network.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
namespace prosperolight
{
struct HostPreferences
{
    bool extensions = false;
    unsigned vrr = 0;     // 0: host default (omit), 1: off, 2: on
    unsigned display = 0; // 0: host default (omit), 1: physical, 2: virtual
    unsigned scale = 100;
    bool optimize = true, mute_host = true, quit_host = false;
    NetworkMode network_mode = NetworkMode::Auto;
    bool match_ps5_display = false;
    unsigned fractional_refresh = 0; // 0: auto, 1: always, 2: never
    // Apollo server commands from the stream menu, and when to ask before one runs:
    // 0: always, 1: only commands marked "Ask before running", 2: never.
    bool commands = false;
    unsigned commands_confirm = 0;
    // Sends Wake-on-LAN once when ProsperoLight starts and this PC is offline.
    bool wake_at_start = false;
    // This PC's bitrate for each codec (MOONLIGHT_VIDEO_CODEC_*), in Mbps; 0: the global one.
    std::array<unsigned, 3> bitrate_mbps{};
    // "Disconnect when idle" (an index of idle::kMinutes; 0: off), and whether that
    // quits the game. quit_host has no say in an idle stop.
    unsigned idle_timeout = 0;
    bool idle_quit = false;
    // Resumes the same game when the network drops the stream (stream_reconnect.hpp).
    bool reconnect = true;
    // Lowers and raises the bitrate of a running stream (auto_bitrate.hpp).
    bool auto_bitrate = false;
    // Stable frame generation IDs, independent of picker order.
    unsigned frame_generation = 0;
};
constexpr unsigned kHostBitrateMax = 1000;
// The per-PC file name: prosperolight-pc-<hash of the PC's identity><suffix>.
inline std::string host_setting_path(const moonlight_config_host_t &host, bool identity,
                                     const char *suffix)
{
    std::string key;
    if (identity && host.unique_id[0])
        key = "id:" + std::string(host.unique_id);
    else
        key = "endpoint:" + std::string(host.address) + ":" +
              std::to_string(moonlight_config_host_port(&host));
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char byte : key)
    {
        hash ^= byte;
        hash *= 1099511628211ull;
    }
    char name[64];
    std::snprintf(name, sizeof(name), "prosperolight-pc-%016llx%s",
                  static_cast<unsigned long long>(hash), suffix);
    return storage::setting_file(name);
}
inline std::string host_preferences_path(const moonlight_config_host_t &host, bool identity = true)
{
    return host_setting_path(host, identity, ".bin");
}
// The PC's server command options (host_commands.hpp), kept by command name.
inline std::string host_commands_path(const moonlight_config_host_t &host, bool identity = true)
{
    return host_setting_path(host, identity, "-commands.txt");
}
// What the player set for this PC's apps (game_library.hpp).
inline std::string host_games_path(const moonlight_config_host_t &host, bool identity = true)
{
    return host_setting_path(host, identity, "-games.txt");
}
// The stream settings of this PC's games (game_settings.hpp).
inline std::string host_game_settings_path(const moonlight_config_host_t &host,
                                           bool identity = true)
{
    return host_setting_path(host, identity, "-game-settings.txt");
}
inline bool read_host_preferences(const std::string &path, HostPreferences &p)
{
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    unsigned char b[28]{};
    const auto size = std::fread(b, 1, sizeof(b), f);
    const bool ok =
        std::fgetc(f) == EOF && !std::ferror(f) &&
        ((b[3] == 1 && size == 11) || (b[3] == 2 && size == 12) || (b[3] == 3 && size == 14) ||
         (b[3] == 4 && size == 16) || (b[3] == 5 && size == 17) || (b[3] == 6 && size == 23) ||
         (b[3] == 7 && size == 25) || (b[3] == 8 && size == 26) || (b[3] == 9 && size == 27) ||
         (b[3] == 10 && size == 28));
    std::fclose(f);
    if (!ok || b[0] != 'P' || b[1] != 'L' || b[2] != 'H' || b[4] > 1 || b[5] > 2 || b[6] > 2 ||
        b[7] < 50 || b[7] > 100 || b[8] > 1 || b[9] > 1 || b[10] > 1 || b[11] > 2 || b[12] > 1 ||
        b[13] > 2 || b[14] > 1 || b[15] > 2 || b[16] > 1 || b[23] >= idle::kTimeoutCount ||
        b[24] > 1 || b[25] > 1 || b[26] > 1 || b[27] > 7)
        return false;
    std::array<unsigned, 3> bitrates{};
    for (std::size_t i = 0; i < bitrates.size(); ++i)
    {
        bitrates[i] = b[17 + 2 * i] | static_cast<unsigned>(b[18 + 2 * i]) << 8;
        if (bitrates[i] > kHostBitrateMax)
            return false;
    }
    p = {b[4] != 0,
         b[5],
         b[6],
         b[7],
         b[8] != 0,
         b[9] != 0,
         b[10] != 0,
         static_cast<NetworkMode>(b[11]),
         b[12] != 0,
         b[13],
         b[14] != 0,
         b[15],
         b[16] != 0,
         bitrates,
         b[23],
         b[24] != 0,
         b[3] < 8 || b[25] != 0, // on for files from before the setting
         b[26] != 0,
         b[27] == 5 ? 0u : b[27]}; // Retired 60 Hz Control. Keep the other saved IDs stable.
    return true;
}
inline bool host_preferences_save(const moonlight_config_host_t &host, const HostPreferences &p);
inline HostPreferences host_preferences(const moonlight_config_host_t *host, bool migrate = true)
{
    HostPreferences p;
    p.optimize = client_preferences().optimize;
    p.mute_host = client_preferences().mute_host;
    p.quit_host = host_quit_enabled();
    if (host && !read_host_preferences(host_preferences_path(*host), p) && host->unique_id[0] &&
        read_host_preferences(host_preferences_path(*host, false), p))
        if (migrate)
            (void)host_preferences_save(*host, p);
    return p;
}
inline bool host_preferences_save(const moonlight_config_host_t &host, const HostPreferences &p)
{
    if (p.network_mode > NetworkMode::Remote || p.vrr > 2 || p.display > 2 || p.scale < 50 ||
        p.scale > 100 || p.fractional_refresh > 2 || p.commands_confirm > 2 ||
        p.idle_timeout >= idle::kTimeoutCount || p.frame_generation > 7)
        return false;
    for (const unsigned bitrate : p.bitrate_mbps)
        if (bitrate > kHostBitrateMax)
            return false;
    auto path = host_preferences_path(host), tmp = path + ".tmp";
    FILE *f = std::fopen(tmp.c_str(), "wb");
    if (!f)
        return false;
    const unsigned char b[] = {'P',
                               'L',
                               'H',
                               10,
                               static_cast<unsigned char>(p.extensions),
                               static_cast<unsigned char>(p.vrr),
                               static_cast<unsigned char>(p.display),
                               static_cast<unsigned char>(p.scale),
                               static_cast<unsigned char>(p.optimize),
                               static_cast<unsigned char>(p.mute_host),
                               static_cast<unsigned char>(p.quit_host),
                               static_cast<unsigned char>(p.network_mode),
                               static_cast<unsigned char>(p.match_ps5_display),
                               static_cast<unsigned char>(p.fractional_refresh),
                               static_cast<unsigned char>(p.commands),
                               static_cast<unsigned char>(p.commands_confirm),
                               static_cast<unsigned char>(p.wake_at_start),
                               static_cast<unsigned char>(p.bitrate_mbps[0] & 0xff),
                               static_cast<unsigned char>(p.bitrate_mbps[0] >> 8),
                               static_cast<unsigned char>(p.bitrate_mbps[1] & 0xff),
                               static_cast<unsigned char>(p.bitrate_mbps[1] >> 8),
                               static_cast<unsigned char>(p.bitrate_mbps[2] & 0xff),
                               static_cast<unsigned char>(p.bitrate_mbps[2] >> 8),
                               static_cast<unsigned char>(p.idle_timeout),
                               static_cast<unsigned char>(p.idle_quit),
                               static_cast<unsigned char>(p.reconnect),
                               static_cast<unsigned char>(p.auto_bitrate),
                               static_cast<unsigned char>(p.frame_generation)};
    bool ok = std::fwrite(b, 1, sizeof(b), f) == sizeof(b);
    int closed = std::fclose(f);
    if (!ok || closed || std::rename(tmp.c_str(), path.c_str()))
    {
        std::remove(tmp.c_str());
        return false;
    }
    // Identity has become available: replace the pre-pairing endpoint preference.
    if (host.unique_id[0])
        std::remove(host_preferences_path(host, false).c_str());
    return true;
}
inline void host_preferences_remove(const moonlight_config_host_t &host)
{
    std::remove(host_preferences_path(host).c_str());
    std::remove(host_preferences_path(host, false).c_str());
    std::remove(host_commands_path(host).c_str());
    std::remove(host_commands_path(host, false).c_str());
    std::remove(host_games_path(host).c_str());
    std::remove(host_games_path(host, false).c_str());
    std::remove(host_game_settings_path(host).c_str());
    std::remove(host_game_settings_path(host, false).c_str());
}
} // namespace prosperolight
