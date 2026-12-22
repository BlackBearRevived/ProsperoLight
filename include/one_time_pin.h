/*
 * ps5-native-app-boilerplate - One-time PINs created on an Apollo host.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <stdbool.h>
#include <string.h>

#define ONE_TIME_PIN_LENGTH 4
#define ONE_TIME_PASSPHRASE_MIN_LENGTH 4 // Apollo refuses a shorter one
#define ONE_TIME_PASSPHRASE_MAX_LENGTH 64

static inline bool one_time_pin_valid(const char *pin)
{
    if (!pin)
        return false;
    for (int i = 0; i < ONE_TIME_PIN_LENGTH; ++i)
        if (pin[i] < '0' || pin[i] > '9')
            return false;
    return pin[ONE_TIME_PIN_LENGTH] == '\0';
}

static inline bool one_time_passphrase_valid(const char *passphrase)
{
    const size_t length = passphrase ? strlen(passphrase) : 0;
    return length >= ONE_TIME_PASSPHRASE_MIN_LENGTH && length <= ONE_TIME_PASSPHRASE_MAX_LENGTH;
}
