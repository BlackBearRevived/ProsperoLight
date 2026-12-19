/*
 * ps5-native-app-boilerplate - Per-console pairing name preference.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "app_storage.hpp"
#include "console_name.h"
#include "user_profiles.hpp"

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

extern "C" int ps5_get_random(void *output, std::size_t length);

namespace prosperolight
{

inline constexpr char kConsoleNameFile[] = "prosperolight-console-name.txt";

// Match the credentials in use until a pending profile switch takes effect.
inline std::string console_name_path()
{
    return profiles::using_own_identity() ? storage::setting_file(kConsoleNameFile)
                                          : storage::console_setting_file(kConsoleNameFile);
}

// A display label only. Choose it once, before even the first PC is known,
// without creating a certificate or reading a console hardware identifier.
inline std::string new_console_name()
{
    std::uint16_t suffix = 0;
    if (ps5_get_random(&suffix, sizeof(suffix)) != 0)
        suffix =
            static_cast<std::uint16_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    char name[9];
    std::snprintf(name, sizeof(name), "PS5-%04X", static_cast<unsigned>(suffix));
    return name;
}

// Missing or invalid data leaves name empty. On an I/O error, return false
// so the caller does not overwrite an existing name it could not read.
inline bool read_console_name(std::string &name)
{
    name.clear();
    const auto path = console_name_path();
    FILE *file = std::fopen(path.c_str(), "rb");
    if (!file)
        return errno == ENOENT;
    char bytes[CONSOLE_NAME_MAX_LENGTH + 1]{};
    const auto size = std::fread(bytes, 1, sizeof(bytes), file);
    const bool ok = std::ferror(file) == 0;
    if (std::fclose(file) != 0 || !ok)
        return false;
    if (size < sizeof(bytes) && std::strlen(bytes) == size && console_name_valid(bytes))
        name.assign(bytes, size);
    return true;
}

inline bool save_console_name(const char *name)
{
    if (!console_name_valid(name))
        return false;
    const auto path = console_name_path();
    const auto temporary = path + ".tmp";
    FILE *file = std::fopen(temporary.c_str(), "wb");
    if (!file)
        return false;
    const auto size = std::strlen(name);
    const bool written = std::fwrite(name, 1, size, file) == size;
    if (std::fclose(file) != 0 || !written || std::rename(temporary.c_str(), path.c_str()) != 0)
    {
        std::remove(temporary.c_str());
        return false;
    }
    return true;
}

} // namespace prosperolight
