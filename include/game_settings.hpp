/*
 * ps5-native-app-boilerplate - ProsperoLight game settings: what one game streams with.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A game's own values, kept per PC on the console. Whatever a game does not set follows
 * the PC (its bitrate) and then the settings for every PC. A text file of its own, so
 * versions without it keep reading the favourites:
 *
 *   PLGS1
 *   <app id>|<key>=<value> <key>=<value> ...|<name>
 *
 * The values are the numbers the launcher saves elsewhere (MOONLIGHT_*). A key or value
 * this version does not know is left out, the others of its line still count. Games are
 * recognized as in game_library.hpp: by name, and by id when two share one.
 */
#pragma once

#include "bitrate_preset.hpp"
#include "bitrate_suggestion.hpp"
#include "game_library.hpp"
#include "moonlight_gyro_mouse.hpp"
#include "moonlight_stream.hpp"
#include "presentation_preferences.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace prosperolight::game_settings
{
struct Settings
{
    std::optional<unsigned> resolution; // MOONLIGHT_STREAM_RESOLUTION_*
    std::optional<unsigned> fps;
    std::optional<unsigned> codec;  // MOONLIGHT_VIDEO_CODEC_*
    std::optional<unsigned> hdr;    // MOONLIGHT_HDR_*
    std::optional<unsigned> chroma; // MOONLIGHT_CHROMA_*
    std::optional<unsigned> bitrate_mbps;
    std::optional<unsigned> pacing;     // moonlight::presentation_mode()
    std::optional<unsigned> mouse_mode; // the stream starts in mouse mode
    std::optional<unsigned> gyro_mode;  // gyro_mouse::Mode

    bool operator==(const Settings &) const = default;
    bool blank() const
    {
        return *this == Settings{};
    }
};

struct Field
{
    const char *key;
    std::optional<unsigned> Settings::*value;
    unsigned minimum, maximum;
};
constexpr unsigned kBitrateMinimum = 10;
inline constexpr Field kFields[] = {
    {"resolution", &Settings::resolution, 0, MOONLIGHT_STREAM_RESOLUTION_720P},
    {"fps", &Settings::fps, MOONLIGHT_STREAM_FPS_MIN, MOONLIGHT_STREAM_FPS_MAX},
    {"codec", &Settings::codec, 0, MOONLIGHT_VIDEO_CODEC_PYROWAVE},
    {"hdr", &Settings::hdr, 0, MOONLIGHT_HDR_SDR10},
    {"chroma", &Settings::chroma, 0, MOONLIGHT_CHROMA_444},
    {"bitrate", &Settings::bitrate_mbps, kBitrateMinimum, kHostBitrateMax},
    {"pacing", &Settings::pacing, 0, 2},
    {"mouse", &Settings::mouse_mode, 0, 1},
    {"gyro", &Settings::gyro_mode, 0, static_cast<unsigned>(gyro_mouse::ModeCount) - 1u},
};

struct Entry
{
    std::string name;
    int id = 0;
    Settings settings;

    bool blank() const
    {
        return settings.blank();
    }
};

struct Store
{
    std::vector<Entry> entries;
};

// ---- the file --------------------------------------------------------------

inline bool parse_entry(const std::string &line, Entry &out)
{
    out = {};
    char *end = nullptr;
    const long id = std::strtol(line.c_str(), &end, 10);
    if (end == line.c_str() || *end != '|')
        return false;
    const std::size_t values = static_cast<std::size_t>(end - line.c_str()) + 1;
    const std::size_t name = line.find('|', values);
    if (name == std::string::npos)
        return false;
    out.id = static_cast<int>(id);
    out.name = game_library::stored_name(line.c_str() + name + 1);
    for (std::size_t at = values; at < name;)
    {
        const std::size_t stop = std::min(line.find(' ', at), name);
        const std::string word = line.substr(at, stop - at);
        at = stop + 1;
        const std::size_t equals = word.find('=');
        if (equals == std::string::npos || equals + 1 == word.size() ||
            word.find_first_not_of("0123456789", equals + 1) != std::string::npos ||
            word.size() - equals > 6)
            continue;
        const unsigned long value = std::strtoul(word.c_str() + equals + 1, nullptr, 10);
        for (const Field &field : kFields)
            if (word.compare(0, equals, field.key) == 0 && value >= field.minimum &&
                value <= field.maximum)
                out.settings.*field.value = static_cast<unsigned>(value);
    }
    return !out.name.empty() && !out.blank();
}

// False when there is no file, or none this version can read: `store` is then empty.
inline bool load(const std::string &path, Store &store)
{
    store = {};
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (!file)
        return false;
    char line[512];
    const bool known = std::fgets(line, sizeof(line), file) && std::strcmp(line, "PLGS1\n") == 0;
    Entry entry;
    while (known && store.entries.size() < game_library::kEntriesMax &&
           std::fgets(line, sizeof(line), file))
    {
        line[std::strcspn(line, "\r\n")] = '\0';
        if (parse_entry(line, entry))
            store.entries.push_back(entry);
    }
    std::fclose(file);
    return known;
}

inline bool save(const std::string &path, const Store &store)
{
    const std::string temporary = path + ".tmp";
    std::FILE *file = std::fopen(temporary.c_str(), "wb");
    if (!file)
        return false;
    bool ok = std::fputs("PLGS1\n", file) >= 0;
    for (const Entry &entry : store.entries)
    {
        std::string line = std::to_string(entry.id) + "|";
        for (const Field &field : kFields)
            if (const auto &value = entry.settings.*field.value)
                line += (line.back() == '|' ? "" : " ") + std::string(field.key) + "=" +
                        std::to_string(*value);
        line += "|" + entry.name + "\n";
        ok = ok && std::fputs(line.c_str(), file) >= 0;
    }
    ok = std::fclose(file) == 0 && ok;
    if (ok && std::rename(temporary.c_str(), path.c_str()) == 0)
        return true;
    std::remove(temporary.c_str());
    return false;
}

// A PC's games. Until the PC's identity is known their file goes by the address.
inline Store load(const moonlight_config_host_t &host)
{
    Store store;
    if (!load(host_game_settings_path(host), store) && host.unique_id[0])
        (void)load(host_game_settings_path(host, false), store);
    return store;
}

inline bool save(const moonlight_config_host_t &host, const Store &store)
{
    if (!save(host_game_settings_path(host), store))
        return false;
    if (host.unique_id[0])
        std::remove(host_game_settings_path(host, false).c_str());
    return true;
}

// Changes one saved game through `change(Settings &)`: for the end of a stream, and for the
// stream itself.
template <typename Change>
bool edit(const moonlight_config_host_t &host, int id, const char *name, Change change)
{
    Store store = load(host);
    return game_library::edit(store, id, name, [&](Entry &entry) { change(entry.settings); }) &&
           save(host, store);
}

// ---- what a stream starts with ---------------------------------------------

// The highest bitrate the menus offer for a codec: PyroWave works in the hundreds of Mbps.
constexpr unsigned bitrate_max(unsigned codec)
{
    return codec == MOONLIGHT_VIDEO_CODEC_PYROWAVE ? 1000u : 300u;
}

/**
 * @brief Puts a game's own values over the settings for every PC.
 *
 * `options` holds the global settings and gets the final ones. The rules of Stream quality
 * hold for the result, whichever level each value came from: H.264 has no HDR and no 10 bits, and
 * 4:4:4 needs PyroWave. The game's own value wins; between two of its own, the codec.
 * `host_bitrates` is the PC's own bitrate per codec, 0 for none. Without either, `preset`
 * (moonlight::bitrate_preset) gives PyroWave the bitrate for the final settings.
 */
inline void resolve(const Settings &own, const std::array<unsigned, 3> &host_bitrates,
                    moonlight_stream_options_t &options,
                    unsigned preset = moonlight::bitrate_preset::Custom)
{
    options.stream_resolution = own.resolution.value_or(options.stream_resolution);
    options.stream_fps = own.fps.value_or(options.stream_fps);
    if (own.codec || own.hdr)
    {
        options.video_codec = own.codec.value_or(options.video_codec);
        options.hdr_enabled = own.hdr.value_or(options.hdr_enabled);
        if (options.video_codec == MOONLIGHT_VIDEO_CODEC_H264 && options.hdr_enabled)
        {
            if (own.codec)
                options.hdr_enabled = 0;
            else
                options.video_codec = MOONLIGHT_VIDEO_CODEC_HEVC;
        }
    }
    options.chroma_sampling = own.chroma.value_or(options.chroma_sampling);
    if ((own.codec || own.chroma) && options.video_codec != MOONLIGHT_VIDEO_CODEC_PYROWAVE)
        options.chroma_sampling = MOONLIGHT_CHROMA_420;

    const unsigned codec = moonlight::streamed_codec(options.video_codec, options.hdr_enabled != 0);
    if (own.bitrate_mbps)
        options.bitrate_kbps = *own.bitrate_mbps * 1000u;
    else if (codec < host_bitrates.size() && host_bitrates[codec])
        options.bitrate_kbps = host_bitrates[codec] * 1000u;
    else if (const unsigned mbps = moonlight::bitrate_preset::mbps(preset, options))
        options.bitrate_kbps = mbps * 1000u;

    options.game = {};
    options.game.own = (own.bitrate_mbps ? MOONLIGHT_GAME_OWN_BITRATE : 0u) |
                       (own.pacing ? MOONLIGHT_GAME_OWN_PACING : 0u) |
                       (own.mouse_mode ? MOONLIGHT_GAME_OWN_MOUSE_MODE : 0u) |
                       (own.gyro_mode ? MOONLIGHT_GAME_OWN_GYRO : 0u);
    options.game.pacing = own.pacing.value_or(0);
    options.game.mouse_mode = own.mouse_mode.value_or(0);
    options.game.gyro_mode = own.gyro_mode.value_or(0);
}

enum class Correction
{
    none,
    hdr_off, // the codec now chosen has no HDR and no 10 bits
    hevc,    // HDR or 10-bit SDR was asked for with H.264
};

/**
 * @brief Keeps a game's own values possible after the player changed one of them.
 *
 * `changed` is what the player just chose, so it stays. `global` holds the settings for
 * every PC. Tells what else the player should hear about.
 */
inline Correction correct(const Settings &before, Settings &own,
                          std::optional<unsigned> Settings::*changed,
                          const moonlight_stream_options_t &global)
{
    if (own.hdr.value_or(0) && own.codec.value_or(global.video_codec) == MOONLIGHT_VIDEO_CODEC_H264)
    {
        if (changed == &Settings::hdr)
            own.codec = MOONLIGHT_VIDEO_CODEC_HEVC;
        else
            own.hdr.reset();
    }
    moonlight_stream_options_t was = global, now = global;
    resolve(before, {}, was);
    resolve(own, {}, now);
    if (own.chroma.value_or(MOONLIGHT_CHROMA_420) == MOONLIGHT_CHROMA_444 &&
        now.video_codec != MOONLIGHT_VIDEO_CODEC_PYROWAVE)
        own.chroma.reset();
    if (own.bitrate_mbps && was.video_codec != now.video_codec)
        own.bitrate_mbps = std::min(*own.bitrate_mbps, bitrate_max(now.video_codec));
    if (changed == &Settings::codec && was.hdr_enabled && !now.hdr_enabled)
        return Correction::hdr_off;
    if (changed == &Settings::hdr && was.video_codec != now.video_codec)
        return Correction::hevc;
    return Correction::none;
}

// The frame pacing of one stream: the Test Lab's, the game's, or the saved setting.
inline unsigned stream_pacing(const moonlight_stream_options_t &options)
{
    if (options.session_overrides.enabled)
        return options.session_overrides.pacing;
    if (options.game.own & MOONLIGHT_GAME_OWN_PACING)
        return options.game.pacing;
    return moonlight::presentation_mode();
}

// Gyro aiming for every game, as the stream menu saved it (panel_load_extras).
inline unsigned saved_gyro_mode()
{
    unsigned char bytes[12]{};
    std::FILE *file =
        std::fopen(storage::setting_file("prosperolight-stream-extras.bin").c_str(), "rb");
    if (!file)
        return gyro_mouse::ModeOff;
    const bool valid = std::fread(bytes, 1, sizeof(bytes), file) == sizeof(bytes) &&
                       std::memcmp(bytes, "PLX\1", 4) == 0 && bytes[9] < gyro_mouse::ModeCount;
    std::fclose(file);
    return valid ? bytes[9] : static_cast<unsigned>(gyro_mouse::ModeOff);
}
} // namespace prosperolight::game_settings
