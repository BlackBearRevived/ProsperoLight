/*
 * ps5-native-app-boilerplate - ProsperoLight Games page: which apps it lists, and in what order.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "game_library.hpp"

#include "third_party/utf8proc/utf8proc.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace launcher
{

// A name without case and accents, to compare by.
inline std::string folded(const char *name)
{
    utf8proc_uint8_t *mapped = nullptr;
    const utf8proc_ssize_t length = utf8proc_map(
        reinterpret_cast<const utf8proc_uint8_t *>(name), 0, &mapped,
        static_cast<utf8proc_option_t>(UTF8PROC_NULLTERM | UTF8PROC_STABLE | UTF8PROC_DECOMPOSE |
                                       UTF8PROC_COMPAT | UTF8PROC_CASEFOLD | UTF8PROC_STRIPMARK));
    std::string out;
    if (length >= 0 && mapped)
    {
        out.assign(reinterpret_cast<const char *>(mapped), static_cast<std::size_t>(length));
    }
    else
    {
        // Not valid UTF-8, such as a long name cut inside a character.
        out = name;
        for (char &c : out)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c - 'A' + 'a');
    }
    std::free(mapped);
    // Stores write "Baldur\u2019s"; keyboards type "Baldur's".
    static constexpr char kCurly[] = "\xE2\x80\x99";
    for (std::size_t at = out.find(kCurly); at != std::string::npos; at = out.find(kCurly, at))
        out.replace(at, sizeof(kCurly) - 1, "'");
    return out;
}

// The positions in `apps` the page lists, in its order. Favourites come first in every order.
// Hidden apps are left out unless shown; the running one, and one a forwarder asked for, never
// are. `entries` is what game_library::match() found for each app. With a `search`, a folded()
// text, only apps whose name contains it are listed.
template <typename App>
std::vector<unsigned> arranged(const prosperolight::game_library::Library &library,
                               const std::vector<App> &apps, const std::vector<int> &entries,
                               int running_id, int asked_id, const std::string &search = {})
{
    using prosperolight::game_library::Sort;
    struct Row
    {
        unsigned index = 0;
        bool favourite = false;
        std::int64_t played = 0;
        std::string name;
    };
    std::vector<Row> rows;
    rows.reserve(apps.size());
    for (std::size_t i = 0; i < apps.size(); ++i)
    {
        Row row;
        row.index = static_cast<unsigned>(i);
        if (entries[i] >= 0)
        {
            const auto &entry = library.entries[static_cast<std::size_t>(entries[i])];
            const bool wanted =
                apps[i].id != 0 && (apps[i].id == running_id || apps[i].id == asked_id);
            if (entry.hidden && !library.show_hidden && !wanted)
                continue;
            row.favourite = entry.favourite;
            row.played = entry.played;
        }
        if (library.sort == Sort::name || !search.empty())
            row.name = folded(apps[i].name);
        if (row.name.find(search) == std::string::npos)
            continue;
        rows.push_back(std::move(row));
    }
    std::stable_sort(rows.begin(), rows.end(),
                     [&](const Row &a, const Row &b)
                     {
                         if (a.favourite != b.favourite)
                             return a.favourite;
                         if (library.sort == Sort::name)
                             return a.name < b.name;
                         if (library.sort == Sort::recent)
                             return a.played > b.played;
                         return false;
                     });
    std::vector<unsigned> order;
    order.reserve(rows.size());
    for (const Row &row : rows)
        order.push_back(row.index);
    return order;
}

} // namespace launcher
