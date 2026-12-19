/*
 * ps5-native-app-boilerplate - Profile storage.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "app_storage.hpp"
#include "console_name_preferences.hpp"
#include "moonlight_config.hpp"
#include "user_profiles.hpp"
#include <cerrno>
#include <cstring>
#include <sys/stat.h>

namespace profiles::detail
{
inline bool directory(const std::string &path)
{
    struct stat info
    {
    };
    return mkdir(path.c_str(), 0700) == 0 ||
           (stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode));
}

inline bool copy_file(const std::string &source, const std::string &destination)
{
    FILE *file = std::fopen(source.c_str(), "rb");
    if (!file)
        return false;
    char buffer[4096];
    std::string data;
    while (const auto count = std::fread(buffer, 1, sizeof(buffer), file))
    {
        data.append(buffer, count);
        if (data.size() > 1024 * 1024)
            break;
    }
    const bool ok = std::feof(file) && !std::ferror(file) && data.size() <= 1024 * 1024;
    std::fclose(file);
    return ok && write(destination, data);
}

// The first snapshot includes PCs and their overrides. Explicit imports only
// transfer preferences, never another user's hosts, trust store or identity.
inline bool copy_config(const std::string &from, const std::string &to, bool first)
{
    DIR *dir = opendir(from.c_str());
    if (!dir)
        return false;
    bool ok = true;
    while (ok)
    {
        errno = 0;
        const dirent *entry = readdir(dir);
        if (!entry)
        {
            ok = errno == 0;
            break;
        }
        const std::string name = entry->d_name;
        if (name.find("prosperolight-") != 0 || name == "prosperolight-logging.bin" ||
            name == prosperolight::kConsoleNameFile || name.find(".tmp") != std::string::npos ||
            name.find(".part") != std::string::npos)
            continue;
        const auto path = from + "/" + name;
        if (!first && name == "prosperolight-config.bin")
        {
            moonlight_config_t current{}, incoming{};
            struct stat info
            {
            };
            if (!moonlight_config_load(&current) &&
                (stat(storage::paths().config, &info) == 0 || errno != ENOENT))
            {
                ok = false;
                break;
            }
            ok = moonlight_config_load_from(&incoming, path.c_str());
            incoming.host_count = current.host_count;
            incoming.selected_host = current.selected_host;
            std::memcpy(incoming.hosts, current.hosts, sizeof(current.hosts));
            ok = ok && moonlight_config_save(&incoming);
        }
        else if (first || name.find("prosperolight-pc-") != 0)
            ok = copy_file(path, to + "/" + name);
    }
    closedir(dir);
    return ok;
}

inline bool select_profile(const std::string &root, int user, const std::string &name)
{
    auto &paths = storage::g_paths;
    paths.console_config = root + "/config";
    session = {};
    session.root = root;
    if (user > 0)
    {
        session.launch_user = user;
        session.id = std::to_string(user);
        session.name = name.empty() ? session.id : name;
    }
    const auto mode = read(root + "/profile-mode", "shared");
    if (mode == "shared")
        return true;
    if (mode != "user" || !available())
        return false;

    const auto users = root + "/users";
    const auto folder = users + "/" + session.id;
    const auto config = folder + "/config";
    if (!directory(users) || !directory(folder) || !directory(config))
        return false;

    const auto ready = folder + "/ready";
    const auto state = read(ready, "new");
    if (state != "1")
    {
        if (state != "new" || !copy_config(paths.console_config, config, true) ||
            !write(ready, "1"))
            return false;
    }
    session.folder = folder;
    session.selected = session.requested = true;
    (void)write(folder + "/name", session.name);
    std::snprintf(paths.config, sizeof(paths.config), "%s/prosperolight-config.bin",
                  config.c_str());
    std::snprintf(paths.config_temporary, sizeof(paths.config_temporary),
                  "%s/prosperolight-config.tmp", config.c_str());

    const auto identity = read(folder + "/identity", "shared");
    if (identity == "own")
    {
        session.private_selected = session.private_requested = true;
        if (!directory(folder + "/pairing"))
            return false;
        std::snprintf(paths.pairing, sizeof(paths.pairing), "%s/pairing", folder.c_str());
    }
    else if (identity != "shared")
        return false;

    const auto request = folder + "/copy-from";
    const auto source = read(request);
    if (!source.empty())
    {
        const bool shared = source == "shared";
        if ((shared || (valid_id(source) && source != session.id)) &&
            !copy_config(shared ? paths.console_config : users + "/" + source + "/config", config,
                         false))
            std::fprintf(stderr, "[PL] Could not import profile settings\n");
        std::remove(request.c_str());
    }
    return true;
}
} // namespace profiles::detail
