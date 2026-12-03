// ps5-homebrew-ui - The app version, read from the packaged param.json.
// Copyright (C) 2026 BlackBearReloaded
// SPDX-License-Identifier: GPL-3.0-or-later

#include "core/version.hpp"

#include "core/save_file.hpp"

#include <cctype>

namespace hui
{

std::string content_version(std::string_view param_json)
{
    constexpr std::string_view kKey = "\"contentVersion\"";
    const std::size_t key = param_json.find(kKey);
    if (key == std::string_view::npos)
        return {};
    const std::size_t open = param_json.find('"', param_json.find(':', key + kKey.size()));
    if (open == std::string_view::npos)
        return {};
    const std::size_t close = param_json.find('"', open + 1);
    if (close == std::string_view::npos)
        return {};
    const std::string_view value = param_json.substr(open + 1, close - open - 1);
    // N.NNN.NNN or NN.NNN.NNN, as the build and release tooling require.
    if (value.size() != 9 && value.size() != 10)
        return {};
    const std::size_t major = value.size() - 8;
    if (value[major] != '.' || value[major + 4] != '.')
        return {};
    for (std::size_t i = 0; i < value.size(); ++i)
    {
        if (i != major && i != major + 4 &&
            std::isdigit(static_cast<unsigned char>(value[i])) == 0)
            return {};
    }
    return std::string(value);
}

std::string read_content_version(const std::string &path)
{
    std::string text;
    return save::read_file(path, &text) ? content_version(text) : std::string();
}

std::string release_version(std::string version)
{
    if (version.starts_with('0'))
        version.erase(0, 1);
    return version;
}

} // namespace hui
