/*
 * ps5-native-app-boilerplate - Console names used in GameStream pairing.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <stdbool.h>

#define CONSOLE_NAME_MAX_LENGTH 32

// The keyboard, saved preference and pairing requests accept the same ASCII
// alphabet. Count bytes explicitly and never accept a truncated prefix.
static inline bool console_name_valid(const char *name)
{
    if (!name)
        return false;
    bool visible = false;
    for (int i = 0; name[i]; ++i)
    {
        const char c = name[i];
        if (i >= CONSOLE_NAME_MAX_LENGTH)
            return false;
        if (c == ' ')
            continue;
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '_'))
            return false;
        visible = true;
    }
    return visible;
}
