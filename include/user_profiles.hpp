/*
 * ps5-native-app-boilerplate - PS5 user profiles.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <string>
#include <vector>

namespace profiles
{
struct Source
{
    std::string id, name;
};

// The stream and launcher keep the startup selection until process exit.
struct Session
{
    std::string root, id, name, folder;
    int launch_user = -1;
    bool requested = false, selected = false;
    bool private_requested = false, private_selected = false;
};
inline Session session;

inline bool available()
{
    return !session.id.empty() && !session.root.empty();
}
inline bool enabled()
{
    return session.requested;
}
inline bool active()
{
    return session.selected;
}
inline bool own_identity()
{
    return session.private_requested;
}
inline bool using_own_identity()
{
    return session.private_selected;
}
inline std::string user_id()
{
    return session.id;
}
inline std::string user_name()
{
    return session.name;
}

namespace detail
{
inline bool valid_id(const std::string &id)
{
    return !id.empty() && id.size() <= 10 &&
           id.find_first_not_of("0123456789") == std::string::npos;
}

inline std::string read(const std::string &path, const char *missing = "")
{
    char data[128]{};
    FILE *file = std::fopen(path.c_str(), "rb");
    if (!file)
        return errno == ENOENT ? missing : "";
    const auto size = std::fread(data, 1, sizeof(data), file);
    const bool ok = !std::ferror(file) && size < sizeof(data);
    std::fclose(file);
    return ok ? std::string(data, size) : std::string{};
}

inline bool write(const std::string &path, const std::string &value)
{
    const auto temp = path + ".tmp";
    FILE *file = std::fopen(temp.c_str(), "wb");
    if (!file)
        return false;
    const bool ok = std::fwrite(value.data(), 1, value.size(), file) == value.size();
    if (std::fclose(file) == 0 && ok && std::rename(temp.c_str(), path.c_str()) == 0)
        return true;
    std::remove(temp.c_str());
    return false;
}
} // namespace detail

inline bool set_enabled(bool value)
{
    if (!available() || !detail::write(session.root + "/profile-mode", value ? "user" : "shared"))
        return false;
    session.requested = value;
    return true;
}

inline bool set_own_identity(bool value)
{
    if (!active() || !detail::write(session.folder + "/identity", value ? "own" : "shared"))
        return false;
    session.private_requested = value;
    return true;
}

inline std::vector<Source> sources()
{
    std::vector<Source> result{{"", ""}};
    const auto users = session.root + "/users/";
    if (!active())
        return result;
    if (DIR *dir = opendir(users.c_str()))
    {
        while (const dirent *entry = readdir(dir))
        {
            const std::string id = entry->d_name;
            if (detail::valid_id(id) && id != user_id())
            {
                auto name = detail::read(users + id + "/name");
                if (!name.empty())
                    result.push_back({id, name});
            }
        }
        closedir(dir);
    }
    return result;
}

inline bool copy_settings(const std::string &id)
{
    if (!active())
        return false;
    for (const auto &source : sources())
        if (id == source.id)
            return detail::write(session.folder + "/copy-from", id.empty() ? "shared" : id);
    return false;
}
} // namespace profiles
