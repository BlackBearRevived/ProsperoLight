// ps5-native-app-boilerplate / ProsperoLight - Verify LSFG resources without Vulkan.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "pyrowave/lsfg/modules.hpp"

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    try
    {
        auto modules = pl_lsfg::load(argv[1]);
        if (modules.size() != 25)
            return 3;
        for (const auto &entry : modules)
        {
            const auto &words = entry.second;
            if (words.size() < 5 || words[0] != 0x07230203)
                return 4;
        }
        printf("%zu Vulkan shader modules loaded in memory\n", modules.size());
        return 0;
    }
    catch (const std::exception &e)
    {
        fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
