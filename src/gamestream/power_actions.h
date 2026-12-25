/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "../../include/host_sleep.h"

#ifdef __cplusplus
extern "C"
{
#endif

#define GS_SLEEP_TOKEN_CAPACITY 129

    /* What the PC says about sleep, in /serverinfo (without a token) and in
     * /power-actions/v1. */
    typedef struct
    {
        bool known; /* the host has the request (PowerActionVersion 1) */
        bool supported;
        bool allowed;
        char token[GS_SLEEP_TOKEN_CAPACITY]; /* empty unless the PC can sleep now */
    } gs_sleep_offer_t;

    void gs_parse_sleep_offer(const char *xml, size_t length, gs_sleep_offer_t *offer);
    /* The answer to the sleep request itself, from its HTTP status. */
    host_sleep_result_t gs_sleep_answer(int status);

#ifdef __cplusplus
}
#endif
