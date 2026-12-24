/*
 * ps5-native-app-boilerplate - ProsperoLight game library: what the player set per app.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Favourites, hidden apps, the last time each app was started and how the Games
 * page is sorted, kept per PC on the console. A text file:
 *
 *   PLG1 <sort> <show hidden>
 *   <favourite><hidden>|<app id>|<last started, Unix seconds>|<name>
 *
 * An app is known by its name. Sunshine makes the id from the name and the cover
 * image, so a new cover changes the id: the id only tells apart apps that share a
 * name. Apps missing from the PC's list keep their entry for when they return.
 */
#pragma once

#include "host_preferences.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace prosperolight::game_library
{
constexpr std::size_t kEntriesMax = 4096;
constexpr std::size_t kNameBytes = 63; // what the launcher keeps of an app's name

enum class Sort : std::uint8_t
{
    host, // the PC's own order
    name,
    recent,
    count,
};

struct Entry
{
    std::string name;
    int id = 0;
    bool favourite = false;
    bool hidden = false;
    std::int64_t played = 0; // 0: never

    bool blank() const
    {
        return !favourite && !hidden && played == 0;
    }
};

struct Library
{
    Sort sort = Sort::host;
    bool show_hidden = false;
    std::vector<Entry> entries;
};

// The name as it is stored: one line, no longer than the launcher shows it.
inline std::string stored_name(const char *name)
{
    std::string out(name ? name : "");
    if (out.size() > kNameBytes)
        out.resize(kNameBytes);
    for (char &c : out)
        if (c == '\n' || c == '\r' || c == '\0')
            c = ' ';
    return out;
}

inline bool parse_entry(const std::string &line, Entry &out)
{
    if (line.size() < 3 || (line[0] != '0' && line[0] != '1') ||
        (line[1] != '0' && line[1] != '1') || line[2] != '|')
        return false;
    char *end = nullptr;
    const long id = std::strtol(line.c_str() + 3, &end, 10);
    if (end == line.c_str() + 3 || *end != '|')
        return false;
    const char *time = end + 1;
    const long long played = std::strtoll(time, &end, 10);
    if (end == time || *end != '|' || played < 0)
        return false;
    out.favourite = line[0] == '1';
    out.hidden = line[1] == '1';
    out.id = static_cast<int>(id);
    out.played = played;
    out.name = stored_name(end + 1);
    return !out.name.empty();
}

// False when there is no file, or none this version can read: `library` is then the default.
inline bool load(const std::string &path, Library &library)
{
    library = {};
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (!file)
        return false;
    char line[256];
    unsigned sort = 0;
    unsigned show_hidden = 0;
    const bool known = std::fgets(line, sizeof(line), file) &&
                       std::sscanf(line, "PLG1 %u %u", &sort, &show_hidden) == 2;
    if (known)
    {
        library.sort =
            sort < static_cast<unsigned>(Sort::count) ? static_cast<Sort>(sort) : Sort::host;
        library.show_hidden = show_hidden == 1;
        Entry entry;
        while (library.entries.size() < kEntriesMax && std::fgets(line, sizeof(line), file))
        {
            line[std::strcspn(line, "\r\n")] = '\0';
            if (parse_entry(line, entry))
                library.entries.push_back(entry);
        }
    }
    std::fclose(file);
    return known;
}

inline bool save(const std::string &path, const Library &library)
{
    const std::string temporary = path + ".tmp";
    std::FILE *file = std::fopen(temporary.c_str(), "wb");
    if (!file)
        return false;
    bool ok = std::fprintf(file, "PLG1 %u %u\n", static_cast<unsigned>(library.sort),
                           library.show_hidden ? 1u : 0u) > 0;
    for (const Entry &entry : library.entries)
        ok = ok && std::fprintf(file, "%c%c|%d|%lld|%s\n", entry.favourite ? '1' : '0',
                                entry.hidden ? '1' : '0', entry.id,
                                static_cast<long long>(entry.played), entry.name.c_str()) > 0;
    ok = std::fclose(file) == 0 && ok;
    if (ok && std::rename(temporary.c_str(), path.c_str()) == 0)
        return true;
    std::remove(temporary.c_str());
    return false;
}

// A PC's library. Until the PC's identity is known its file goes by the address.
inline Library load(const moonlight_config_host_t &host)
{
    Library library;
    if (!load(host_games_path(host), library) && host.unique_id[0])
        (void)load(host_games_path(host, false), library);
    return library;
}

inline bool save(const moonlight_config_host_t &host, const Library &library)
{
    if (!save(host_games_path(host), library))
        return false;
    if (host.unique_id[0])
        std::remove(host_games_path(host, false).c_str());
    return true;
}

// The entry of each app (an index into library.entries), or -1. `App` has an id and a name.
// `List` is a Library, or another list of entries kept per app (game_settings.hpp).
// An app whose id changed takes over the entry of its name, and the entry its new id: `moved`
// tells that the library needs saving. With several apps of one name that is done only when
// there is a single candidate.
template <typename List, typename App>
std::vector<int> match(List &library, const std::vector<App> &apps, bool *moved = nullptr)
{
    struct Named
    {
        std::vector<int> entries;
        std::vector<std::size_t> apps; // those without an entry of their id
    };
    std::vector<int> found(apps.size(), -1);
    std::unordered_map<std::string, Named> names;
    if (moved)
        *moved = false;
    for (std::size_t i = 0; i < library.entries.size(); ++i)
        names[library.entries[i].name].entries.push_back(static_cast<int>(i));
    for (std::size_t i = 0; i < apps.size(); ++i)
    {
        const auto named = names.find(stored_name(apps[i].name));
        if (named == names.end())
            continue;
        std::vector<int> &entries = named->second.entries;
        for (std::size_t at = 0; at < entries.size() && found[i] < 0; ++at)
        {
            if (library.entries[static_cast<std::size_t>(entries[at])].id != apps[i].id)
                continue;
            found[i] = entries[at];
            entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(at));
        }
        if (found[i] < 0)
            named->second.apps.push_back(i);
    }
    for (const auto &[name, named] : names)
    {
        if (named.apps.size() != 1 || named.entries.size() != 1)
            continue;
        const std::size_t app = named.apps.front();
        found[app] = named.entries.front();
        library.entries[static_cast<std::size_t>(found[app])].id = apps[app].id;
        if (moved)
            *moved = true;
    }
    return found;
}

// Changes one app's entry through `change`, making it if needed and dropping it once it says
// nothing. False when the library is full.
template <typename List, typename Change>
bool edit(List &library, int id, const char *name, Change change)
{
    const std::string wanted = stored_name(name);
    std::size_t at = 0;
    while (at < library.entries.size() &&
           (library.entries[at].id != id || library.entries[at].name != wanted))
        ++at;
    if (at == library.entries.size())
    {
        if (at >= kEntriesMax || wanted.empty())
            return false;
        typename decltype(library.entries)::value_type entry;
        entry.name = wanted;
        entry.id = id;
        library.entries.push_back(std::move(entry));
    }
    change(library.entries[at]);
    if (library.entries[at].blank())
        library.entries.erase(library.entries.begin() + static_cast<std::ptrdiff_t>(at));
    return true;
}

// The PC started or resumed this app for a stream at `now` (Unix seconds).
inline bool record_start(const moonlight_config_host_t &host, int id, const char *name,
                         std::int64_t now)
{
    Library library = load(host);
    return now > 0 && edit(library, id, name, [now](Entry &entry) { entry.played = now; }) &&
           save(host, library);
}
} // namespace prosperolight::game_library
